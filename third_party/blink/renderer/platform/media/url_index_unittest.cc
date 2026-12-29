// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/platform/media/url_index.h"

#include <stdint.h>

#include <list>
#include <string>

#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/strings/string_number_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "media/base/media_switches.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace blink {

class UrlIndexTest : public testing::Test {
 public:
  UrlIndexTest()
      : feature_list_(media::kDisallowMixedOpaqueMediaResponses),
        url_index_(std::make_unique<UrlIndex>(
            nullptr,
            task_environment_.GetMainThreadTaskRunner())) {}

  scoped_refptr<UrlData> GetByUrl(const KURL& url,
                                  UrlData::CorsMode cors_mode) {
    scoped_refptr<UrlData> ret = url_index_->GetByUrl(
        url, cors_mode, UrlData::kNormal, security_origin_);
    EXPECT_EQ(ret->url(), url);
    EXPECT_EQ(ret->cors_mode(), cors_mode);
    return ret;
  }

 protected:
  base::test::SingleThreadTaskEnvironment task_environment_;
  base::test::ScopedFeatureList feature_list_;
  scoped_refptr<const SecurityOrigin> security_origin_ =
      SecurityOrigin::CreateUniqueOpaque();
  std::unique_ptr<UrlIndex> url_index_;
};

TEST_F(UrlIndexTest, SimpleTest) {
  KURL url1("http://foo.bar.com");
  KURL url2("http://foo.bar.com/urgel");
  scoped_refptr<UrlData> a = GetByUrl(url1, UrlData::CORS_UNSPECIFIED);
  // Make sure it's valid, we still shouldn't get the same one.
  a->Use();
  a->set_range_supported();
  EXPECT_TRUE(a->Valid());
  EXPECT_EQ(a, url_index_->TryInsert(a));
  scoped_refptr<UrlData> b = GetByUrl(url1, UrlData::CORS_ANONYMOUS);
  b->Use();
  b->set_range_supported();
  EXPECT_TRUE(b->Valid());
  EXPECT_EQ(b, url_index_->TryInsert(b));
  scoped_refptr<UrlData> c = GetByUrl(url1, UrlData::CORS_USE_CREDENTIALS);
  c->Use();
  c->set_range_supported();
  EXPECT_TRUE(c->Valid());
  EXPECT_EQ(c, url_index_->TryInsert(c));
  scoped_refptr<UrlData> d = GetByUrl(url2, UrlData::CORS_UNSPECIFIED);
  d->Use();
  d->set_range_supported();
  EXPECT_TRUE(d->Valid());
  EXPECT_EQ(d, url_index_->TryInsert(d));

  EXPECT_NE(a, b);
  EXPECT_NE(a, c);
  EXPECT_NE(a, d);
  EXPECT_NE(b, c);
  EXPECT_NE(b, d);
  EXPECT_NE(c, d);
  EXPECT_EQ(a, GetByUrl(url1, UrlData::CORS_UNSPECIFIED));
  EXPECT_EQ(b, GetByUrl(url1, UrlData::CORS_ANONYMOUS));
  EXPECT_EQ(c, GetByUrl(url1, UrlData::CORS_USE_CREDENTIALS));
  EXPECT_EQ(d, GetByUrl(url2, UrlData::CORS_UNSPECIFIED));
}

TEST_F(UrlIndexTest, UrlDataTest) {
  KURL url("http://foo.bar.com");
  scoped_refptr<UrlData> a = GetByUrl(url, UrlData::CORS_UNSPECIFIED);

  // Check default values.
  EXPECT_FALSE(a->range_supported());
  EXPECT_FALSE(a->cacheable());
  EXPECT_EQ(a->length(), kPositionNotSpecified);
  EXPECT_FALSE(a->Valid());

  a->set_length(117);
  EXPECT_EQ(a->length(), 117);

  a->set_cacheable(true);
  EXPECT_TRUE(a->cacheable());

  base::Time now = base::Time::Now();
  base::Time valid_until = now + base::Seconds(500);
  a->set_valid_until(valid_until);
  a->set_range_supported();
  EXPECT_EQ(valid_until, a->valid_until());
  EXPECT_TRUE(a->Valid());

  base::Time last_modified = now - base::Seconds(500);
  a->set_last_modified(last_modified);
  EXPECT_EQ(last_modified, a->last_modified());
}

TEST_F(UrlIndexTest, UseTest) {
  KURL url("http://foo.bar.com");
  scoped_refptr<UrlData> a = GetByUrl(url, UrlData::CORS_UNSPECIFIED);
  EXPECT_FALSE(a->Valid());
  a->Use();
  a->set_range_supported();
  EXPECT_TRUE(a->Valid());
}

TEST_F(UrlIndexTest, TryInsert) {
  KURL url("http://foo.bar.com");
  scoped_refptr<UrlData> a = GetByUrl(url, UrlData::CORS_UNSPECIFIED);
  scoped_refptr<UrlData> c = GetByUrl(url, UrlData::CORS_UNSPECIFIED);
  scoped_refptr<UrlData> invalid_entry =
      GetByUrl(url, UrlData::CORS_UNSPECIFIED);
  scoped_refptr<UrlData> mismatched_origin =
      GetByUrl(url, UrlData::CORS_UNSPECIFIED);
  scoped_refptr<UrlData> mismatched_opaque =
      GetByUrl(url, UrlData::CORS_UNSPECIFIED);
  scoped_refptr<UrlData> mismatched_length =
      GetByUrl(url, UrlData::CORS_UNSPECIFIED);
  EXPECT_NE(a, c);
  EXPECT_FALSE(a->Valid());
  base::Time now = base::Time::Now();
  base::Time last_modified = now - base::Seconds(500);
  base::Time valid_until = now + base::Seconds(500);

  // Not sharable yet. (no ranges)
  EXPECT_EQ(a, url_index_->TryInsert(a));
  EXPECT_NE(a, GetByUrl(url, UrlData::CORS_UNSPECIFIED));
  a->set_last_modified(last_modified);

  // Not sharable yet. (no ranges)
  EXPECT_EQ(a, url_index_->TryInsert(a));
  EXPECT_NE(a, GetByUrl(url, UrlData::CORS_UNSPECIFIED));

  // Now we should be able to insert it into the index.
  a->set_range_supported();
  a->set_valid_until(valid_until);
  EXPECT_TRUE(a->Valid());
  EXPECT_EQ(a, url_index_->TryInsert(a));
  EXPECT_EQ(a, GetByUrl(url, UrlData::CORS_UNSPECIFIED));

  // |a| becomes expired...
  a->set_valid_until(now - base::Seconds(100));
  EXPECT_FALSE(a->Valid());
  scoped_refptr<UrlData> b = GetByUrl(url, UrlData::CORS_UNSPECIFIED);
  EXPECT_NE(a, b);

  b->set_range_supported();
  b->set_valid_until(valid_until);
  b->set_last_modified(last_modified);
  b->SetDataOrigin({.origin = url});
  EXPECT_TRUE(b->Valid());

  EXPECT_EQ(b, url_index_->TryInsert(b));
  EXPECT_EQ(b, GetByUrl(url, UrlData::CORS_UNSPECIFIED));

  c->set_range_supported();
  c->set_valid_until(valid_until);
  c->set_last_modified(last_modified);
  c->SetDataOrigin({.origin = url});
  EXPECT_TRUE(c->Valid());

  // B is still valid, so it should be preferred over C.
  EXPECT_EQ(b, url_index_->TryInsert(c));
  EXPECT_EQ(b, GetByUrl(url, UrlData::CORS_UNSPECIFIED));

  // If a new entry is not valid, TryInsert should return it rather than the
  // existing indexed entry.
  EXPECT_FALSE(invalid_entry->Valid());
  EXPECT_EQ(invalid_entry, url_index_->TryInsert(invalid_entry));

  // If a new valid entry has a mismatched data origin, MergeFrom fails and
  // TryInsert should return the new entry rather than the incompatible indexed
  // entry.
  mismatched_origin->set_range_supported();
  mismatched_origin->set_valid_until(valid_until);
  mismatched_origin->set_last_modified(last_modified);
  mismatched_origin->SetDataOrigin({.origin = KURL()});
  EXPECT_TRUE(mismatched_origin->Valid());
  EXPECT_EQ(mismatched_origin, url_index_->TryInsert(mismatched_origin));

  // If a new valid entry has a mismatched CORS cross-origin taint state,
  // MergeFrom fails and TryInsert should return the new entry rather than
  // tainting the indexed non-opaque entry.
  mismatched_opaque->set_range_supported();
  mismatched_opaque->set_valid_until(valid_until);
  mismatched_opaque->set_last_modified(last_modified);
  mismatched_opaque->SetDataOrigin(
      {.origin = url, .is_cors_cross_origin = true});
  EXPECT_TRUE(mismatched_opaque->Valid());
  EXPECT_EQ(mismatched_opaque, url_index_->TryInsert(mismatched_opaque));
  EXPECT_FALSE(b->is_cors_cross_origin());

  // If a new valid entry has a mismatched length, MergeFrom fails and
  // TryInsert should return the new entry rather than overwriting the indexed
  // entry's length.
  b->set_length(1000);
  mismatched_length->set_range_supported();
  mismatched_length->set_valid_until(valid_until);
  mismatched_length->set_last_modified(last_modified);
  mismatched_length->SetDataOrigin({.origin = url});
  mismatched_length->set_length(500);
  EXPECT_TRUE(mismatched_length->Valid());
  EXPECT_EQ(mismatched_length, url_index_->TryInsert(mismatched_length));
  EXPECT_EQ(b->length(), 1000);
}

TEST_F(UrlIndexTest, GetByUrlCacheDisabled) {
  KURL url("http://foo.bar.com");
  UrlData::CorsMode cors = UrlData::CORS_UNSPECIFIED;

  scoped_refptr<UrlData> url_data =
      url_index_->GetByUrl(url, cors, UrlData::kNormal, security_origin_);
  url_data->Use();
  url_data->set_range_supported();
  EXPECT_TRUE(url_data->Valid());
  url_index_->TryInsert(url_data);

  EXPECT_EQ(url_data, url_index_->GetByUrl(url, cors, UrlData::kNormal,
                                           security_origin_));
  EXPECT_NE(url_data, url_index_->GetByUrl(url, cors, UrlData::kCacheDisabled,
                                           security_origin_));
}

TEST_F(UrlIndexTest, CanAcceptDataFrom) {
  KURL url("http://foo.bar.com");
  KURL data_url;
  scoped_refptr<UrlData> a = GetByUrl(url, UrlData::CORS_UNSPECIFIED);
  EXPECT_FALSE(a->has_cross_origin_redirect());
  EXPECT_TRUE(a->CanAcceptDataFrom(
      {.origin = data_url, .is_cors_cross_origin = false}));
  EXPECT_TRUE(
      a->CanAcceptDataFrom({.origin = url, .is_cors_cross_origin = true}));

  // Setting the data origin pins the origin, opacity, and (in no-cors mode)
  // cross-origin redirect state.
  a->SetDataOrigin({.origin = data_url,
                    .is_cors_cross_origin = false,
                    .has_cross_origin_redirect = false});
  EXPECT_FALSE(a->has_cross_origin_redirect());
  EXPECT_TRUE(a->CanAcceptDataFrom({.origin = data_url,
                                    .is_cors_cross_origin = false,
                                    .has_cross_origin_redirect = false}));
  EXPECT_FALSE(a->CanAcceptDataFrom({.origin = url,
                                     .is_cors_cross_origin = false,
                                     .has_cross_origin_redirect = false}));
  EXPECT_FALSE(a->CanAcceptDataFrom({.origin = data_url,
                                     .is_cors_cross_origin = true,
                                     .has_cross_origin_redirect = false}));
  EXPECT_FALSE(a->CanAcceptDataFrom({.origin = data_url,
                                     .is_cors_cross_origin = false,
                                     .has_cross_origin_redirect = true}));

  // A pre-response CrossOriginFail() latches `is_cors_cross_origin()` while
  // `data_origin_` is still unset; `CanAcceptDataFrom()` must reject a
  // subsequent non-opaque response before `SetDataOrigin()` is called.
  scoped_refptr<UrlData> cross_origin_failed =
      GetByUrl(url, UrlData::CORS_UNSPECIFIED);
  cross_origin_failed->CrossOriginFail();
  EXPECT_TRUE(cross_origin_failed->is_cors_cross_origin());
  EXPECT_FALSE(cross_origin_failed->CanAcceptDataFrom(
      {.origin = url, .is_cors_cross_origin = false}));
  EXPECT_TRUE(cross_origin_failed->CanAcceptDataFrom(
      {.origin = url, .is_cors_cross_origin = true}));

  // Identical URLs with opaque origins (such as `blob:null/...` after
  // `URL.revokeObjectURL()` or `data:` URLs) must remain compatible with
  // themselves even when `kDisallowMixedOpaqueMediaResponses` is disabled.
  {
    base::test::ScopedFeatureList disable_mixed_opaque;
    disable_mixed_opaque.InitAndDisableFeature(
        media::kDisallowMixedOpaqueMediaResponses);
    const KURL revoked_null_blob_url(
        "blob:null/12345678-1234-1234-1234-123456789abc");
    const KURL other_null_blob_url(
        "blob:null/87654321-4321-4321-4321-cba987654321");
    scoped_refptr<UrlData> blob_data =
        GetByUrl(revoked_null_blob_url, UrlData::CORS_UNSPECIFIED);
    blob_data->SetDataOrigin({.origin = revoked_null_blob_url});
    EXPECT_TRUE(
        blob_data->CanAcceptDataFrom({.origin = revoked_null_blob_url}));
    EXPECT_FALSE(blob_data->CanAcceptDataFrom({.origin = other_null_blob_url}));
    EXPECT_FALSE(blob_data->CanAcceptDataFrom({.origin = KURL()}));
  }

  // Merging two entries via `TryInsert()` before either has a `data_origin_`
  // must not falsely pin `data_origin_` to `KURL()`.
  const KURL unpinned_url("http://unpinned.example/v.mp4");
  scoped_refptr<UrlData> unpinned1 =
      GetByUrl(unpinned_url, UrlData::CORS_UNSPECIFIED);
  scoped_refptr<UrlData> unpinned2 =
      GetByUrl(unpinned_url, UrlData::CORS_UNSPECIFIED);
  unpinned1->Use();
  unpinned1->set_range_supported();
  EXPECT_EQ(unpinned1, url_index_->TryInsert(unpinned1));
  unpinned2->Use();
  unpinned2->set_range_supported();
  EXPECT_EQ(unpinned1, url_index_->TryInsert(unpinned2));
  EXPECT_TRUE(unpinned1->CanAcceptDataFrom({.origin = unpinned_url}));

  // In CORS mode, CORS-validated responses may mix direct and cross-origin
  // redirected range responses as long as CORS opacity matches, and
  // `SetDataOrigin()` latches `has_cross_origin_redirect()` monotonically.
  scoped_refptr<UrlData> cors_data = GetByUrl(url, UrlData::CORS_ANONYMOUS);
  cors_data->SetDataOrigin({.origin = url, .has_cross_origin_redirect = false});
  EXPECT_TRUE(
      cors_data->CanAcceptDataFrom({.origin = KURL("http://other.bar.com"),
                                    .has_cross_origin_redirect = true}));
  cors_data->SetDataOrigin({.origin = KURL("http://other.bar.com"),
                            .has_cross_origin_redirect = true});
  EXPECT_TRUE(cors_data->has_cross_origin_redirect());
  cors_data->SetDataOrigin({.origin = url, .has_cross_origin_redirect = false});
  EXPECT_TRUE(cors_data->has_cross_origin_redirect());
}

TEST_F(UrlIndexTest, DestructionWithOrphanedUrlData) {
  KURL url("http://foo.bar.com");
  scoped_refptr<UrlData> a = GetByUrl(url, UrlData::CORS_UNSPECIFIED);

  KURL url2("http://foo2.bar.com");
  scoped_refptr<UrlData> b = GetByUrl(url2, UrlData::CORS_UNSPECIFIED);

  a->Use();
  a->set_range_supported();
  EXPECT_EQ(a, url_index_->TryInsert(a));

  url_index_.reset();
  task_environment_.RunUntilIdle();

  EXPECT_FALSE(a->url_index());
  EXPECT_FALSE(b->url_index());
  EXPECT_TRUE(a->HasFailed());
  EXPECT_FALSE(a->Valid());
}

TEST_F(UrlIndexTest, RedirectToPreservesCrossOrigin) {
  KURL url1("http://foo.bar.com");
  KURL url2("http://bar.foo.com");
  scoped_refptr<UrlData> a = GetByUrl(url1, UrlData::CORS_UNSPECIFIED);
  scoped_refptr<UrlData> b = GetByUrl(url2, UrlData::CORS_UNSPECIFIED);

  EXPECT_FALSE(a->is_cors_cross_origin());
  EXPECT_FALSE(b->is_cors_cross_origin());
  EXPECT_FALSE(a->has_cross_origin_redirect());
  EXPECT_FALSE(b->has_cross_origin_redirect());
  EXPECT_FALSE(a->passed_timing_allow_origin_check());
  EXPECT_FALSE(b->passed_timing_allow_origin_check());

  a->SetDataOrigin({.origin = url1,
                    .is_cors_cross_origin = true,
                    .has_cross_origin_redirect = true});
  a->set_passed_timing_allow_origin_check(false);
  b->set_passed_timing_allow_origin_check(true);
  EXPECT_TRUE(b->passed_timing_allow_origin_check());
  a->RedirectTo(b);

  EXPECT_TRUE(a->is_cors_cross_origin());
  EXPECT_TRUE(b->is_cors_cross_origin());
  EXPECT_TRUE(a->has_cross_origin_redirect());
  EXPECT_TRUE(b->has_cross_origin_redirect());
  // A TAO failure on `a` latches onto `b` across `RedirectTo()`.
  EXPECT_FALSE(b->passed_timing_allow_origin_check());
  b->set_passed_timing_allow_origin_check(true);
  EXPECT_FALSE(b->passed_timing_allow_origin_check());
}

TEST_F(UrlIndexTest, AllowGzip) {
  KURL url("http://foo.bar.com");

  // 1. Get UrlData with kAllowGzip and insert it into index.
  scoped_refptr<UrlData> a = url_index_->GetByUrl(
      url, UrlData::CORS_UNSPECIFIED, UrlData::kNormal, security_origin_,
      media::DataSource::EncodingMode::kAllowGzip);
  EXPECT_EQ(a->encoding_mode(), media::DataSource::EncodingMode::kAllowGzip);
  a->Use();
  a->set_range_supported();
  EXPECT_TRUE(a->Valid());
  EXPECT_EQ(a, url_index_->TryInsert(a));

  // 2. Get UrlData with kIdentity (should be a cache miss / new instance).
  scoped_refptr<UrlData> b = url_index_->GetByUrl(
      url, UrlData::CORS_UNSPECIFIED, UrlData::kNormal, security_origin_,
      media::DataSource::EncodingMode::kIdentity);
  EXPECT_EQ(b->encoding_mode(), media::DataSource::EncodingMode::kIdentity);
  EXPECT_NE(a, b);

  // 3. Get UrlData with kAllowGzip again (should be a cache hit, returns 'a').
  scoped_refptr<UrlData> c = url_index_->GetByUrl(
      url, UrlData::CORS_UNSPECIFIED, UrlData::kNormal, security_origin_,
      media::DataSource::EncodingMode::kAllowGzip);
  EXPECT_EQ(a, c);

  // 4. Insert 'b' (kIdentity) into the index.
  b->Use();
  b->set_range_supported();
  EXPECT_TRUE(b->Valid());
  EXPECT_EQ(b, url_index_->TryInsert(b));

  // 5. Get UrlData with kIdentity again (should be a cache hit, returns 'b').
  scoped_refptr<UrlData> d = url_index_->GetByUrl(
      url, UrlData::CORS_UNSPECIFIED, UrlData::kNormal, security_origin_,
      media::DataSource::EncodingMode::kIdentity);
  EXPECT_EQ(b, d);
}

TEST_F(UrlIndexTest, SecurityOriginIsolation) {
  KURL url("http://foo.bar.com/video.mp4");
  auto origin1 = SecurityOrigin::CreateFromString("http://foo.bar.com");
  auto origin2 = SecurityOrigin::CreateFromString("http://attacker.com");

  scoped_refptr<UrlData> a = url_index_->GetByUrl(url, UrlData::CORS_ANONYMOUS,
                                                  UrlData::kNormal, origin1);
  a->Use();
  a->set_range_supported();
  a->SetDataOrigin({.origin = url, .is_cors_cross_origin = false});
  EXPECT_TRUE(a->Valid());
  EXPECT_EQ(a, url_index_->TryInsert(a));

  // Same-origin lookup hits the cached entry.
  EXPECT_EQ(a, url_index_->GetByUrl(
                   url, UrlData::CORS_ANONYMOUS, UrlData::kNormal,
                   SecurityOrigin::CreateFromString("http://foo.bar.com")));

  // Cross-origin lookup does not reuse the cached entry from origin1.
  scoped_refptr<UrlData> b = url_index_->GetByUrl(url, UrlData::CORS_ANONYMOUS,
                                                  UrlData::kNormal, origin2);
  EXPECT_NE(a, b);

  // Inserting `b` (a CORS-validated response for `origin2`) does not merge
  // into or overwrite `a`.
  b->Use();
  b->set_range_supported();
  b->SetDataOrigin({.origin = url, .is_cors_cross_origin = false});
  EXPECT_TRUE(b->Valid());
  EXPECT_EQ(b, url_index_->TryInsert(b));
  EXPECT_EQ(a, url_index_->GetByUrl(url, UrlData::CORS_ANONYMOUS,
                                    UrlData::kNormal, origin1));
  EXPECT_FALSE(a->is_cors_cross_origin());
  EXPECT_EQ(b, url_index_->GetByUrl(url, UrlData::CORS_ANONYMOUS,
                                    UrlData::kNormal, origin2));
  EXPECT_FALSE(b->is_cors_cross_origin());

  // Distinct opaque origins also do not reuse each other's cached entries.
  auto opaque1 = SecurityOrigin::CreateUniqueOpaque();
  auto opaque2 = SecurityOrigin::CreateUniqueOpaque();
  scoped_refptr<UrlData> c = url_index_->GetByUrl(url, UrlData::CORS_ANONYMOUS,
                                                  UrlData::kNormal, opaque1);
  c->Use();
  c->set_range_supported();
  EXPECT_EQ(c, url_index_->TryInsert(c));
  EXPECT_EQ(c, url_index_->GetByUrl(url, UrlData::CORS_ANONYMOUS,
                                    UrlData::kNormal, opaque1));
  EXPECT_NE(c, url_index_->GetByUrl(url, UrlData::CORS_ANONYMOUS,
                                    UrlData::kNormal, opaque2));
}

TEST_F(UrlIndexTest, ServiceWorkerModeIsolation) {
  KURL url("http://foo.bar.com/video.mp4");

  scoped_refptr<UrlData> allow_sw = url_index_->GetByUrl(
      url, UrlData::CORS_UNSPECIFIED, UrlData::kNormal, security_origin_,
      media::DataSource::EncodingMode::kIdentity,
      UrlData::ServiceWorkerMode::kAllow);
  EXPECT_EQ(allow_sw->service_worker_mode(),
            UrlData::ServiceWorkerMode::kAllow);
  allow_sw->Use();
  allow_sw->set_range_supported();
  allow_sw->SetDataOrigin({.origin = KURL()});
  EXPECT_EQ(allow_sw, url_index_->TryInsert(allow_sw));

  // A network-redirected lookup (`kSkip`) must not collide with an offline
  // Service Worker-cached entry (`kAllow`), matching
  // `ResourceFetcher::GetCacheIdentifier`.
  scoped_refptr<UrlData> skip_sw = url_index_->GetByUrl(
      url, UrlData::CORS_UNSPECIFIED, UrlData::kNormal, security_origin_,
      media::DataSource::EncodingMode::kIdentity,
      UrlData::ServiceWorkerMode::kSkip);
  scoped_refptr<UrlData> skip_sw2 = url_index_->GetByUrl(
      url, UrlData::CORS_UNSPECIFIED, UrlData::kNormal, security_origin_,
      media::DataSource::EncodingMode::kIdentity,
      UrlData::ServiceWorkerMode::kSkip);
  EXPECT_EQ(skip_sw->service_worker_mode(), UrlData::ServiceWorkerMode::kSkip);
  EXPECT_NE(allow_sw, skip_sw);
  EXPECT_NE(skip_sw, skip_sw2);

  skip_sw->Use();
  skip_sw->set_range_supported();
  skip_sw->SetDataOrigin({.origin = url, .is_cors_cross_origin = false});
  EXPECT_EQ(skip_sw, url_index_->TryInsert(skip_sw));

  // Both entries coexist under their respective `ServiceWorkerMode` keys, and a
  // second `kSkip` entry merges into `skip_sw`.
  EXPECT_EQ(allow_sw,
            url_index_->GetByUrl(url, UrlData::CORS_UNSPECIFIED,
                                 UrlData::kNormal, security_origin_,
                                 media::DataSource::EncodingMode::kIdentity,
                                 UrlData::ServiceWorkerMode::kAllow));
  EXPECT_EQ(skip_sw,
            url_index_->GetByUrl(url, UrlData::CORS_UNSPECIFIED,
                                 UrlData::kNormal, security_origin_,
                                 media::DataSource::EncodingMode::kIdentity,
                                 UrlData::ServiceWorkerMode::kSkip));

  skip_sw2->Use();
  skip_sw2->set_range_supported();
  skip_sw2->SetDataOrigin({.origin = url, .is_cors_cross_origin = false});
  skip_sw2->set_passed_timing_allow_origin_check(false);
  skip_sw->set_passed_timing_allow_origin_check(true);
  EXPECT_EQ(skip_sw, url_index_->TryInsert(skip_sw2));
  // Merging `skip_sw2` latches TAO failure onto `skip_sw`.
  EXPECT_FALSE(skip_sw->passed_timing_allow_origin_check());
}

TEST_F(UrlIndexTest, UnindexedBounceBackNeverIndexedOrMerged) {
  KURL start_url("http://attacker.com/bounce");
  KURL target_url("http://foo.bar.com/video.mp4");

  scoped_refptr<UrlData> direct =
      GetByUrl(target_url, UrlData::CORS_UNSPECIFIED);
  direct->Use();
  direct->set_range_supported();
  direct->SetDataOrigin({.origin = target_url});
  EXPECT_EQ(direct, url_index_->TryInsert(direct));

  scoped_refptr<UrlData> bounced = url_index_->NewUnindexedUrlData(
      target_url, UrlData::CORS_UNSPECIFIED, UrlData::kNormal, security_origin_,
      media::DataSource::EncodingMode::kIdentity,
      UrlData::ServiceWorkerMode::kAllow, start_url);
  EXPECT_EQ(bounced->url(), target_url);
  EXPECT_EQ(bounced->request_url(), start_url);
  EXPECT_TRUE(bounced->has_original_request_url());

  bounced->Use();
  bounced->set_range_supported();
  bounced->SetDataOrigin({.origin = target_url,
                          .is_cors_cross_origin = true,
                          .has_cross_origin_redirect = true});
  EXPECT_TRUE(bounced->Valid());

  // `TryInsert` returns `bounced` without indexing it or merging it into
  // `direct`.
  EXPECT_EQ(bounced, url_index_->TryInsert(bounced));
  EXPECT_EQ(direct, GetByUrl(target_url, UrlData::CORS_UNSPECIFIED));
  EXPECT_FALSE(direct->is_cors_cross_origin());
  EXPECT_NE(bounced, GetByUrl(start_url, UrlData::CORS_UNSPECIFIED));
}

TEST_F(UrlIndexTest, KeyRemovalAndSlotReuse) {
  KURL url("http://foo.bar.com/reusable.mp4");
  scoped_refptr<UrlData> first = GetByUrl(url, UrlData::CORS_UNSPECIFIED);
  first->Use();
  first->set_range_supported();
  first->SetDataOrigin({.origin = url});
  EXPECT_EQ(first, url_index_->TryInsert(first));
  EXPECT_EQ(first, GetByUrl(url, UrlData::CORS_UNSPECIFIED));

  // Evicting an empty `UrlData` removes its `UrlData::Key` from `indexed_data_`
  // (leaving a deleted slot in the underlying `HashMap`), and subsequent
  // lookups and re-insertions cleanly reuse the table.
  first->multibuffer()->OnEmpty();

  scoped_refptr<UrlData> second = GetByUrl(url, UrlData::CORS_UNSPECIFIED);
  EXPECT_NE(first, second);
  second->Use();
  second->set_range_supported();
  second->SetDataOrigin({.origin = url});
  EXPECT_EQ(second, url_index_->TryInsert(second));
  EXPECT_EQ(second, GetByUrl(url, UrlData::CORS_UNSPECIFIED));
}

TEST_F(UrlIndexTest, FailRemovesUrlDataFromUrlIndex) {
  KURL url("http://foo.bar.com/video.mp4");
  scoped_refptr<UrlData> a = GetByUrl(url, UrlData::CORS_UNSPECIFIED);
  a->Use();
  a->set_range_supported();
  a->set_length(2345);
  EXPECT_TRUE(a->Valid());
  EXPECT_EQ(a, url_index_->TryInsert(a));
  EXPECT_EQ(a, GetByUrl(url, UrlData::CORS_UNSPECIFIED));

  a->Fail();
  EXPECT_FALSE(a->Valid());
  EXPECT_NE(a, GetByUrl(url, UrlData::CORS_UNSPECIFIED));
}

TEST_F(UrlIndexTest, OpaqueServiceWorkerOriginRequiresExactUrlMatch) {
  KURL req_url("https://attacker.example/audio.mp3");
  KURL secret_url("https://victim.example/secret");
  KURL probe_url("https://victim.example/probe?len=100");
  KURL cdn_edge1("https://cdn.example/video.mp4?token=1");
  KURL cdn_edge2("https://cdn.example/video.mp4?token=2");

  // Native opaque responses allow same-origin URL changes across redirects
  // (e.g. CDN token/edge redirects).
  scoped_refptr<UrlData> native_opaque =
      GetByUrl(cdn_edge1, UrlData::CORS_UNSPECIFIED);
  native_opaque->SetDataOrigin(
      {.origin = cdn_edge1, .is_cors_cross_origin = true});
  EXPECT_TRUE(native_opaque->CanAcceptDataFrom(
      {.origin = cdn_edge2, .is_cors_cross_origin = true}));
  // A service worker opaque response for the same URL cannot be mixed onto a
  // native opaque UrlData (e.g. if the worker re-fetches the same URL with
  // different credentials).
  EXPECT_FALSE(native_opaque->CanAcceptDataFrom(
      {.origin = cdn_edge1,
       .is_cors_cross_origin = true,
       .was_fetched_via_service_worker = true}));

  // Even when `kDisallowMixedOpaqueMediaResponses` is disabled, an incoming
  // opaque service worker response with a different same-origin URL must still
  // be rejected on a natively-established opaque UrlData.
  {
    base::test::ScopedFeatureList disable_mixed_opaque;
    disable_mixed_opaque.InitAndDisableFeature(
        media::kDisallowMixedOpaqueMediaResponses);
    EXPECT_FALSE(native_opaque->CanAcceptDataFrom(
        {.origin = cdn_edge2,
         .is_cors_cross_origin = true,
         .was_fetched_via_service_worker = true}));
  }

  // When an opaque response was fetched via a service worker, exact response
  // URL equality and matching service worker provenance are required.
  scoped_refptr<UrlData> sw_opaque =
      GetByUrl(req_url, UrlData::CORS_UNSPECIFIED);
  sw_opaque->SetDataOrigin({.origin = secret_url,
                            .is_cors_cross_origin = true,
                            .was_fetched_via_service_worker = true});
  EXPECT_TRUE(
      sw_opaque->CanAcceptDataFrom({.origin = secret_url,
                                    .is_cors_cross_origin = true,
                                    .was_fetched_via_service_worker = true}));
  EXPECT_FALSE(
      sw_opaque->CanAcceptDataFrom({.origin = probe_url,
                                    .is_cors_cross_origin = true,
                                    .was_fetched_via_service_worker = true}));
  EXPECT_FALSE(
      sw_opaque->CanAcceptDataFrom({.origin = secret_url,
                                    .is_cors_cross_origin = true,
                                    .was_fetched_via_service_worker = false}));

  // Non-opaque service worker responses continue to use same-origin matching.
  KURL same_origin_1("https://attacker.example/part1");
  KURL same_origin_2("https://attacker.example/part2");
  scoped_refptr<UrlData> sw_non_opaque =
      GetByUrl(req_url, UrlData::CORS_UNSPECIFIED);
  sw_non_opaque->SetDataOrigin({.origin = same_origin_1,
                                .is_cors_cross_origin = false,
                                .was_fetched_via_service_worker = true});
  EXPECT_TRUE(sw_non_opaque->CanAcceptDataFrom(
      {.origin = same_origin_2,
       .is_cors_cross_origin = false,
       .was_fetched_via_service_worker = true}));
}

TEST_F(UrlIndexTest, OpaqueServiceWorkerOriginNotIndexedOrMerged) {
  KURL req_url("https://attacker.example/audio.mp3");
  KURL secret_url("https://victim.example/secret");

  // Opaque responses fetched via a service worker must not be inserted into
  // UrlIndex, even when the service worker re-requests the exact same URL
  // `req_url` (e.g. with modified credentials).
  scoped_refptr<UrlData> sw_opaque =
      GetByUrl(req_url, UrlData::CORS_UNSPECIFIED);
  sw_opaque->Use();
  sw_opaque->set_range_supported();
  sw_opaque->set_length(2345);
  sw_opaque->SetDataOrigin({.origin = req_url,
                            .is_cors_cross_origin = true,
                            .was_fetched_via_service_worker = true});
  EXPECT_TRUE(sw_opaque->Valid());
  EXPECT_EQ(sw_opaque, url_index_->TryInsert(sw_opaque));
  EXPECT_NE(sw_opaque, GetByUrl(req_url, UrlData::CORS_UNSPECIFIED));

  // Even when kDisallowOpaqueMediaUrlIndexing is disabled (so direct opaque
  // entries are indexed), an opaque service worker entry for the same key must
  // neither merge with nor replace the indexed native entry.
  {
    base::test::ScopedFeatureList disable_opaque_indexing;
    disable_opaque_indexing.InitAndDisableFeature(
        kDisallowOpaqueMediaUrlIndexing);
    scoped_refptr<UrlData> native_opaque =
        GetByUrl(req_url, UrlData::CORS_UNSPECIFIED);
    native_opaque->Use();
    native_opaque->set_range_supported();
    native_opaque->set_length(1000);
    native_opaque->SetDataOrigin(
        {.origin = req_url, .is_cors_cross_origin = true});
    EXPECT_TRUE(native_opaque->Valid());
    EXPECT_EQ(native_opaque, url_index_->TryInsert(native_opaque));
    EXPECT_EQ(native_opaque, GetByUrl(req_url, UrlData::CORS_UNSPECIFIED));

    EXPECT_EQ(sw_opaque, url_index_->TryInsert(sw_opaque));
    EXPECT_EQ(native_opaque, GetByUrl(req_url, UrlData::CORS_UNSPECIFIED));
    EXPECT_EQ(native_opaque->length(), 1000);

    // A native opaque response whose data_origin() was upgraded in-place from
    // HTTP to HTTPS (without a service worker) is also indexed when the kill
    // switch is disabled.
    KURL http_media_url("http://cdn.example/media.mp4");
    KURL https_media_url("https://cdn.example/media.mp4");
    scoped_refptr<UrlData> upgraded_opaque =
        GetByUrl(http_media_url, UrlData::CORS_UNSPECIFIED);
    upgraded_opaque->Use();
    upgraded_opaque->set_range_supported();
    upgraded_opaque->SetDataOrigin(
        {.origin = https_media_url, .is_cors_cross_origin = true});
    EXPECT_TRUE(upgraded_opaque->Valid());
    EXPECT_EQ(upgraded_opaque, url_index_->TryInsert(upgraded_opaque));
    EXPECT_EQ(upgraded_opaque,
              GetByUrl(http_media_url, UrlData::CORS_UNSPECIFIED));
  }

  // Non-opaque service worker entries are still indexed and shared.
  KURL same_origin_url("https://example.com/media.mp4");
  KURL same_origin_sw_url("https://example.com/cached_media.mp4");
  scoped_refptr<UrlData> sw_non_opaque =
      GetByUrl(same_origin_url, UrlData::CORS_UNSPECIFIED);
  sw_non_opaque->Use();
  sw_non_opaque->set_range_supported();
  sw_non_opaque->SetDataOrigin({.origin = same_origin_sw_url,
                                .is_cors_cross_origin = false,
                                .was_fetched_via_service_worker = true});
  EXPECT_TRUE(sw_non_opaque->Valid());
  EXPECT_EQ(sw_non_opaque, url_index_->TryInsert(sw_non_opaque));
  EXPECT_EQ(sw_non_opaque,
            GetByUrl(same_origin_url, UrlData::CORS_UNSPECIFIED));
}

// Regression test for crbug.com/598900931 and crbug.com/598920557: direct
// opaque responses must not be indexed, returned, merged, or allowed to replace
// existing UrlIndex entries while kDisallowOpaqueMediaUrlIndexing is enabled.
TEST_F(UrlIndexTest, DirectOpaqueResponsesNotIndexedOrMerged) {
  const KURL opaque_url("https://victim.example/audio.mp3");

  // Range-supported direct opaque entries are neither indexed nor merged with
  // concurrent loads of the same URL.
  scoped_refptr<UrlData> opaque1 =
      GetByUrl(opaque_url, UrlData::CORS_UNSPECIFIED);
  scoped_refptr<UrlData> opaque2 =
      GetByUrl(opaque_url, UrlData::CORS_UNSPECIFIED);
  ASSERT_NE(opaque1, opaque2);
  opaque1->Use();
  opaque1->set_range_supported();
  opaque1->set_length(1024);
  opaque1->SetDataOrigin({.origin = opaque_url, .is_cors_cross_origin = true});
  EXPECT_TRUE(opaque1->Valid());
  EXPECT_EQ(opaque1, url_index_->TryInsert(opaque1));
  EXPECT_NE(opaque1, GetByUrl(opaque_url, UrlData::CORS_UNSPECIFIED));

  opaque2->Use();
  opaque2->set_range_supported();
  opaque2->set_length(1024);
  opaque2->SetDataOrigin({.origin = opaque_url, .is_cors_cross_origin = true});
  EXPECT_EQ(opaque2, url_index_->TryInsert(opaque2));
  EXPECT_NE(opaque2, GetByUrl(opaque_url, UrlData::CORS_UNSPECIFIED));

  // Fully cached 0-byte non-range opaque entries are also not indexed.
  const KURL empty_url("https://victim.example/empty");
  scoped_refptr<UrlData> empty_opaque =
      GetByUrl(empty_url, UrlData::CORS_UNSPECIFIED);
  empty_opaque->Use();
  empty_opaque->set_length(0);
  empty_opaque->SetDataOrigin(
      {.origin = empty_url, .is_cors_cross_origin = true});
  EXPECT_TRUE(empty_opaque->FullyCached());
  EXPECT_TRUE(empty_opaque->Valid());
  EXPECT_EQ(empty_opaque, url_index_->TryInsert(empty_opaque));
  EXPECT_NE(empty_opaque, GetByUrl(empty_url, UrlData::CORS_UNSPECIFIED));

  // An opaque entry with a newer strong ETag must not replace or taint an
  // already-indexed non-opaque entry for the same key.
  const KURL shared_url("https://victim.example/shared.mp4");
  scoped_refptr<UrlData> non_opaque =
      GetByUrl(shared_url, UrlData::CORS_UNSPECIFIED);
  scoped_refptr<UrlData> opaque_replacement =
      GetByUrl(shared_url, UrlData::CORS_UNSPECIFIED);
  non_opaque->Use();
  non_opaque->set_range_supported();
  non_opaque->set_length(1024);
  non_opaque->set_etag("\"v1\"");
  non_opaque->SetDataOrigin(
      {.origin = shared_url, .is_cors_cross_origin = false});
  ASSERT_EQ(non_opaque, url_index_->TryInsert(non_opaque));

  opaque_replacement->Use();
  opaque_replacement->set_range_supported();
  opaque_replacement->set_length(2048);
  opaque_replacement->set_etag("\"v2\"");
  opaque_replacement->SetDataOrigin(
      {.origin = shared_url, .is_cors_cross_origin = true});
  EXPECT_EQ(opaque_replacement, url_index_->TryInsert(opaque_replacement));
  EXPECT_EQ(non_opaque, GetByUrl(shared_url, UrlData::CORS_UNSPECIFIED));
  EXPECT_FALSE(non_opaque->is_cors_cross_origin());
  EXPECT_EQ(non_opaque->etag(), "\"v1\"");

  // If an already-indexed entry later becomes opaque (possible only if
  // kDisallowMixedOpaqueMediaResponses is disabled), GetByUrl() must stop
  // returning it and TryInsert() must not merge a non-opaque entry into it.
  {
    base::test::ScopedFeatureList disable_mixed_opaque;
    disable_mixed_opaque.InitAndDisableFeature(
        media::kDisallowMixedOpaqueMediaResponses);
    non_opaque->SetDataOrigin(
        {.origin = shared_url, .is_cors_cross_origin = true});
    ASSERT_TRUE(non_opaque->is_cors_cross_origin());
    scoped_refptr<UrlData> fresh_non_opaque =
        GetByUrl(shared_url, UrlData::CORS_UNSPECIFIED);
    EXPECT_NE(non_opaque, fresh_non_opaque);
    fresh_non_opaque->Use();
    fresh_non_opaque->set_range_supported();
    fresh_non_opaque->set_length(1024);
    fresh_non_opaque->set_etag("\"v1\"");
    fresh_non_opaque->SetDataOrigin(
        {.origin = shared_url, .is_cors_cross_origin = false});
    EXPECT_EQ(fresh_non_opaque, url_index_->TryInsert(fresh_non_opaque));
  }

  // Non-opaque CORS-validated cross-origin entries remain indexed and merged.
  scoped_refptr<UrlData> cors1 = GetByUrl(opaque_url, UrlData::CORS_ANONYMOUS);
  scoped_refptr<UrlData> cors2 = GetByUrl(opaque_url, UrlData::CORS_ANONYMOUS);
  cors1->Use();
  cors1->set_range_supported();
  cors1->SetDataOrigin({.origin = opaque_url, .is_cors_cross_origin = false});
  EXPECT_EQ(cors1, url_index_->TryInsert(cors1));
  EXPECT_EQ(cors1, GetByUrl(opaque_url, UrlData::CORS_ANONYMOUS));
  cors2->Use();
  cors2->set_range_supported();
  cors2->SetDataOrigin({.origin = opaque_url, .is_cors_cross_origin = false});
  EXPECT_EQ(cors1, url_index_->TryInsert(cors2));

  // Disabling the kill switch restores indexing and merging for direct opaque
  // entries.
  {
    base::test::ScopedFeatureList disable_opaque_indexing;
    disable_opaque_indexing.InitAndDisableFeature(
        kDisallowOpaqueMediaUrlIndexing);
    EXPECT_EQ(opaque1, url_index_->TryInsert(opaque1));
    EXPECT_EQ(opaque1, GetByUrl(opaque_url, UrlData::CORS_UNSPECIFIED));
    EXPECT_EQ(opaque1, url_index_->TryInsert(opaque2));
  }
}

TEST_F(UrlIndexTest, RedirectToPropagatesLength) {
  KURL url1("http://foo.bar.com/part1.mp4");
  KURL url2("http://foo.bar.com/part2.mp4");
  scoped_refptr<UrlData> a = GetByUrl(url1, UrlData::CORS_UNSPECIFIED);
  scoped_refptr<UrlData> b = GetByUrl(url2, UrlData::CORS_UNSPECIFIED);

  a->set_length(4096);
  EXPECT_EQ(b->length(), kPositionNotSpecified);

  a->RedirectTo(b);
  EXPECT_EQ(b->length(), 4096);
}

TEST_F(UrlIndexTest,
       NonOpaqueServiceWorkerPlusNativeOpaqueDoesNotSynthesizeOpaqueSwState) {
  base::test::ScopedFeatureList disable_mixed_opaque;
  disable_mixed_opaque.InitAndDisableFeature(
      media::kDisallowMixedOpaqueMediaResponses);

  KURL req_url("https://example.com/a.mp4");
  KURL sw_url("https://example.com/b.mp4");

  // A non-opaque service worker response
  // (`was_fetched_via_service_worker=true`, `is_cors_cross_origin=false`)
  // followed by a native opaque response when the kill-switch is disabled must
  // not synthesize `HasOpaqueServiceWorkerResponse() == true` out of separate
  // responses.
  scoped_refptr<UrlData> sw_non_opaque =
      GetByUrl(req_url, UrlData::CORS_UNSPECIFIED);
  sw_non_opaque->Use();
  sw_non_opaque->set_range_supported();
  sw_non_opaque->set_length(1024);
  sw_non_opaque->SetDataOrigin({.origin = sw_url,
                                .is_cors_cross_origin = false,
                                .was_fetched_via_service_worker = true});
  EXPECT_FALSE(sw_non_opaque->HasOpaqueServiceWorkerResponse());
  ASSERT_EQ(sw_non_opaque, url_index_->TryInsert(sw_non_opaque));

  scoped_refptr<UrlData> native_opaque =
      url_index_->GetByUrl(req_url, UrlData::CORS_UNSPECIFIED,
                           UrlData::kCacheDisabled, security_origin_);
  native_opaque->Use();
  native_opaque->set_range_supported();
  native_opaque->set_length(1024);
  native_opaque->SetDataOrigin({.origin = req_url,
                                .is_cors_cross_origin = true,
                                .was_fetched_via_service_worker = false});
  EXPECT_FALSE(native_opaque->HasOpaqueServiceWorkerResponse());

  // Merging `native_opaque` into `sw_non_opaque` via `TryInsert()` (once lookup
  // mode is normal) must not trip `SetDataOrigin()`'s or `DidReceiveResponse`'s
  // post-`TryInsert()` `CanAcceptDataFrom()` invariant.
  scoped_refptr<UrlData> merge_candidate = url_index_->GetByUrl(
      KURL("https://example.com/other_temp.mp4"), UrlData::CORS_UNSPECIFIED,
      UrlData::kNormal, security_origin_);
  const UrlData::DataOriginInfo native_opaque_info{
      .origin = req_url,
      .is_cors_cross_origin = true,
      .was_fetched_via_service_worker = false};
  merge_candidate->SetDataOrigin(native_opaque_info);
  merge_candidate->set_length(1024);
  EXPECT_TRUE(sw_non_opaque->CanAcceptDataFrom(native_opaque_info));
  sw_non_opaque->SetDataOrigin(native_opaque_info);
  EXPECT_FALSE(sw_non_opaque->HasOpaqueServiceWorkerResponse());
  EXPECT_TRUE(sw_non_opaque->CanAcceptDataFrom(native_opaque_info));

  // RedirectTo() propagates `HasOpaqueServiceWorkerResponse()` when the source
  // actually received an opaque service worker response.
  scoped_refptr<UrlData> actual_opaque_sw =
      GetByUrl(KURL("https://cdn.example/src.mp4"), UrlData::CORS_UNSPECIFIED);
  actual_opaque_sw->SetDataOrigin(
      {.origin = KURL("https://cdn.example/src.mp4"),
       .is_cors_cross_origin = true,
       .was_fetched_via_service_worker = true});
  EXPECT_TRUE(actual_opaque_sw->HasOpaqueServiceWorkerResponse());
  scoped_refptr<UrlData> redirect_dest =
      GetByUrl(KURL("https://cdn.example/dst.mp4"), UrlData::CORS_UNSPECIFIED);
  actual_opaque_sw->RedirectTo(redirect_dest);
  EXPECT_TRUE(redirect_dest->HasOpaqueServiceWorkerResponse());
}

// Regression test for b/590518143: over-long URLs (> url::kMaxURLChars)
// deserialize across Mojo as empty, non-null KURLs (`KURL(KURL(), "")`).
// Invalid/empty response URLs (and opaque null URLs) must be rejected by
// `UrlData::CanAcceptDataFrom()` rather than matching each other.
TEST_F(UrlIndexTest, EmptyOrInvalidResponseUrlRejectedByCanAcceptDataFrom) {
  const KURL empty_deserialized_url(KURL(), "");
  ASSERT_FALSE(empty_deserialized_url.IsNull());
  ASSERT_TRUE(empty_deserialized_url.IsEmpty());
  ASSERT_FALSE(empty_deserialized_url.IsValid());

  const KURL malformed_url("not a valid url");
  ASSERT_FALSE(malformed_url.IsNull());
  ASSERT_FALSE(malformed_url.IsValid());

  scoped_refptr<UrlData> entry = GetByUrl(KURL("https://attacker.example/clip"),
                                          UrlData::CORS_UNSPECIFIED);

  // Empty non-null and malformed URLs are rejected regardless of opacity or
  // service worker provenance.
  EXPECT_FALSE(
      entry->CanAcceptDataFrom({.origin = empty_deserialized_url,
                                .is_cors_cross_origin = true,
                                .was_fetched_via_service_worker = true}));
  EXPECT_FALSE(
      entry->CanAcceptDataFrom({.origin = empty_deserialized_url,
                                .is_cors_cross_origin = true,
                                .was_fetched_via_service_worker = false}));
  EXPECT_FALSE(
      entry->CanAcceptDataFrom({.origin = empty_deserialized_url,
                                .is_cors_cross_origin = false,
                                .was_fetched_via_service_worker = true}));
  EXPECT_FALSE(
      entry->CanAcceptDataFrom({.origin = malformed_url,
                                .is_cors_cross_origin = false,
                                .was_fetched_via_service_worker = false}));

  // Null `KURL()` is rejected whenever the response is opaque/cross-origin
  // without being a cross-origin-redirected synthetic service worker response.
  EXPECT_FALSE(
      entry->CanAcceptDataFrom({.origin = KURL(),
                                .is_cors_cross_origin = true,
                                .was_fetched_via_service_worker = true}));
  EXPECT_FALSE(
      entry->CanAcceptDataFrom({.origin = KURL(),
                                .is_cors_cross_origin = true,
                                .was_fetched_via_service_worker = false}));
  EXPECT_TRUE(
      entry->CanAcceptDataFrom({.origin = KURL(),
                                .is_cors_cross_origin = true,
                                .has_cross_origin_redirect = true,
                                .was_fetched_via_service_worker = true}));
  EXPECT_FALSE(
      entry->CanAcceptDataFrom({.origin = empty_deserialized_url,
                                .is_cors_cross_origin = true,
                                .has_cross_origin_redirect = true,
                                .was_fetched_via_service_worker = true}));

  // Non-opaque synthetic service worker `new Response()` (`KURL()`) continues
  // to be accepted and still rejects an emptied Mojo URL even when
  // `kDisallowMixedOpaqueMediaResponses` is disabled.
  {
    base::test::ScopedFeatureList disable_mixed_opaque;
    disable_mixed_opaque.InitAndDisableFeature(
        media::kDisallowMixedOpaqueMediaResponses);
    entry->SetDataOrigin({.origin = KURL(),
                          .is_cors_cross_origin = false,
                          .was_fetched_via_service_worker = true});
    EXPECT_TRUE(
        entry->CanAcceptDataFrom({.origin = KURL(),
                                  .is_cors_cross_origin = false,
                                  .was_fetched_via_service_worker = true}));
    EXPECT_FALSE(
        entry->CanAcceptDataFrom({.origin = empty_deserialized_url,
                                  .is_cors_cross_origin = true,
                                  .was_fetched_via_service_worker = true}));
    EXPECT_FALSE(
        entry->CanAcceptDataFrom({.origin = empty_deserialized_url,
                                  .is_cors_cross_origin = false,
                                  .was_fetched_via_service_worker = true}));
    EXPECT_FALSE(
        entry->CanAcceptDataFrom({.origin = KURL(),
                                  .is_cors_cross_origin = true,
                                  .was_fetched_via_service_worker = true}));
  }
}

TEST_F(UrlIndexTest, CrossOriginRedirectRequiresExactResponseUrlInNoCorsMode) {
  const KURL upload_url("https://victim.example/download?id=1");
  const KURL private_url("https://victim.example/download?id=2");

  scoped_refptr<UrlData> redirected =
      GetByUrl(upload_url, UrlData::CORS_UNSPECIFIED);
  redirected->SetDataOrigin({.origin = upload_url,
                             .is_cors_cross_origin = true,
                             .has_cross_origin_redirect = true});
  EXPECT_TRUE(
      redirected->CanAcceptDataFrom({.origin = upload_url,
                                     .is_cors_cross_origin = true,
                                     .has_cross_origin_redirect = true}));
  EXPECT_FALSE(
      redirected->CanAcceptDataFrom({.origin = private_url,
                                     .is_cors_cross_origin = true,
                                     .has_cross_origin_redirect = true}));

  // Without any cross-origin redirect or Service Worker involvement, a direct
  // same-origin redirect on the destination origin remains permitted.
  scoped_refptr<UrlData> direct =
      GetByUrl(upload_url, UrlData::CORS_UNSPECIFIED);
  direct->SetDataOrigin({.origin = upload_url,
                         .is_cors_cross_origin = true,
                         .has_cross_origin_redirect = false});
  EXPECT_TRUE(direct->CanAcceptDataFrom({.origin = private_url,
                                         .is_cors_cross_origin = true,
                                         .has_cross_origin_redirect = false}));

  // Disabling `kDisallowMixedOpaqueMediaResponses` restores legacy same-origin
  // matching for cross-origin-redirected no-cors loads.
  {
    base::test::ScopedFeatureList disable_mixed_opaque;
    disable_mixed_opaque.InitAndDisableFeature(
        media::kDisallowMixedOpaqueMediaResponses);
    EXPECT_TRUE(
        redirected->CanAcceptDataFrom({.origin = private_url,
                                       .is_cors_cross_origin = true,
                                       .has_cross_origin_redirect = true}));
  }
}

TEST_F(UrlIndexTest, OpaqueResponsesCannotMixCredentialsOrVerificationState) {
  const KURL secret_url("https://victim.example/secret.mp4");

  // 1. Opaque service worker responses reject mixing credential modes in both
  // directions (`include -> omit` and `omit -> include`).
  scoped_refptr<UrlData> cred_sw =
      GetByUrl(secret_url, UrlData::CORS_UNSPECIFIED);
  cred_sw->SetDataOrigin({.origin = secret_url,
                          .is_cors_cross_origin = true,
                          .was_fetched_via_service_worker = true,
                          .is_unverified_opaque_service_worker_response = false,
                          .request_include_credentials = true});
  EXPECT_TRUE(cred_sw->CanAcceptDataFrom(
      {.origin = secret_url,
       .is_cors_cross_origin = true,
       .was_fetched_via_service_worker = true,
       .is_unverified_opaque_service_worker_response = false,
       .request_include_credentials = true}));
  EXPECT_FALSE(cred_sw->CanAcceptDataFrom(
      {.origin = secret_url,
       .is_cors_cross_origin = true,
       .was_fetched_via_service_worker = true,
       .is_unverified_opaque_service_worker_response = false,
       .request_include_credentials = false}));
  EXPECT_FALSE(cred_sw->CanAcceptDataFrom(
      {.origin = secret_url,
       .is_cors_cross_origin = true,
       .was_fetched_via_service_worker = true,
       .is_unverified_opaque_service_worker_response = true,
       .request_include_credentials = true}));

  scoped_refptr<UrlData> uncred_sw =
      GetByUrl(secret_url, UrlData::CORS_UNSPECIFIED);
  uncred_sw->SetDataOrigin(
      {.origin = secret_url,
       .is_cors_cross_origin = true,
       .was_fetched_via_service_worker = true,
       .is_unverified_opaque_service_worker_response = true,
       .request_include_credentials = false});
  EXPECT_TRUE(uncred_sw->HasUnverifiedOpaqueServiceWorkerResponse());
  // Reflexivity: `CanAcceptDataFrom()` remains true for the exact parameters
  // just passed to `SetDataOrigin()`.
  EXPECT_TRUE(uncred_sw->CanAcceptDataFrom(
      {.origin = secret_url,
       .is_cors_cross_origin = true,
       .was_fetched_via_service_worker = true,
       .is_unverified_opaque_service_worker_response = true,
       .request_include_credentials = false}));
  EXPECT_FALSE(uncred_sw->CanAcceptDataFrom(
      {.origin = secret_url,
       .is_cors_cross_origin = true,
       .was_fetched_via_service_worker = true,
       .is_unverified_opaque_service_worker_response = true,
       .request_include_credentials = true}));
  EXPECT_FALSE(uncred_sw->CanAcceptDataFrom(
      {.origin = secret_url,
       .is_cors_cross_origin = true,
       .was_fetched_via_service_worker = true,
       .is_unverified_opaque_service_worker_response = false,
       .request_include_credentials = false}));

  // 2. `DataOriginInfo::MergeRedirectFlagsFrom()` and `RedirectTo()` propagate
  // latched origin flags to the redirect destination `UrlData`.
  const KURL dest_url("https://victim.example/dest.mp4");
  UrlData::DataOriginInfo redirected_info{.origin = dest_url,
                                          .has_cross_origin_redirect = true,
                                          .request_include_credentials = false};
  redirected_info.MergeRedirectFlagsFrom(*uncred_sw);
  EXPECT_EQ(redirected_info.origin, dest_url);
  EXPECT_TRUE(redirected_info.is_cors_cross_origin);
  EXPECT_TRUE(redirected_info.has_cross_origin_redirect);
  EXPECT_TRUE(redirected_info.was_fetched_via_service_worker);
  EXPECT_TRUE(redirected_info.is_unverified_opaque_service_worker_response);
  EXPECT_FALSE(redirected_info.request_include_credentials);

  scoped_refptr<UrlData> redirect_dest =
      GetByUrl(dest_url, UrlData::CORS_UNSPECIFIED);
  uncred_sw->RedirectTo(redirect_dest);
  EXPECT_TRUE(redirect_dest->HasUnverifiedOpaqueServiceWorkerResponse());
  EXPECT_FALSE(redirect_dest->CanAcceptDataFrom(
      {.origin = secret_url,
       .is_cors_cross_origin = true,
       .was_fetched_via_service_worker = true,
       .is_unverified_opaque_service_worker_response = true,
       .request_include_credentials = true}));

  // 3. When kDisallowOpaqueMediaUrlIndexing is disabled, indexed direct opaque
  // entries still do not merge across mismatched credential modes. Obtain both
  // `kNormal` entries before inserting the first so `TryInsert()` exercises
  // `UrlData::MergeFrom()` on the same key.
  {
    base::test::ScopedFeatureList disable_opaque_indexing;
    disable_opaque_indexing.InitAndDisableFeature(
        kDisallowOpaqueMediaUrlIndexing);
    scoped_refptr<UrlData> indexed_cred =
        GetByUrl(secret_url, UrlData::CORS_UNSPECIFIED);
    scoped_refptr<UrlData> uncred_same_key =
        GetByUrl(secret_url, UrlData::CORS_UNSPECIFIED);
    ASSERT_NE(indexed_cred, uncred_same_key);

    indexed_cred->Use();
    indexed_cred->set_range_supported();
    indexed_cred->set_length(1024);
    indexed_cred->SetDataOrigin({.origin = secret_url,
                                 .is_cors_cross_origin = true,
                                 .request_include_credentials = true});
    ASSERT_EQ(indexed_cred, url_index_->TryInsert(indexed_cred));

    uncred_same_key->Use();
    uncred_same_key->set_range_supported();
    uncred_same_key->set_length(1024);
    const UrlData::DataOriginInfo uncred_direct_info{
        .origin = secret_url,
        .is_cors_cross_origin = true,
        .request_include_credentials = false};
    uncred_same_key->SetDataOrigin(uncred_direct_info);
    EXPECT_FALSE(indexed_cred->CanAcceptDataFrom(uncred_direct_info));
    // `MergeFrom()` rejects the mismatch, so `TryInsert()` returns
    // `uncred_same_key` unmerged and leaves `indexed_cred` untouched.
    EXPECT_EQ(uncred_same_key, url_index_->TryInsert(uncred_same_key));
    EXPECT_EQ(indexed_cred, GetByUrl(secret_url, UrlData::CORS_UNSPECIFIED));
    EXPECT_FALSE(indexed_cred->CanAcceptDataFrom(uncred_direct_info));
  }

  // 4. Non-opaque CORS_ANONYMOUS responses may mix credentialed same-origin
  // and uncredentialed cross-origin responses (e.g. same-origin -> cross-origin
  // CORS redirects), including across `TryInsert()` / `MergeFrom()`.
  const KURL cors_url("https://example.com/cors_video.mp4");
  const KURL cors_cdn_url("https://cdn.example/cors_video.mp4");
  scoped_refptr<UrlData> cors_data =
      GetByUrl(cors_url, UrlData::CORS_ANONYMOUS);
  scoped_refptr<UrlData> cors_data_uncred =
      GetByUrl(cors_url, UrlData::CORS_ANONYMOUS);
  ASSERT_NE(cors_data, cors_data_uncred);

  const UrlData::DataOriginInfo cors_same_origin_info{
      .origin = cors_url,
      .is_cors_cross_origin = false,
      .request_include_credentials = true};
  const UrlData::DataOriginInfo cors_cross_origin_info{
      .origin = cors_cdn_url,
      .is_cors_cross_origin = false,
      .has_cross_origin_redirect = true,
      .request_include_credentials = false};

  cors_data->Use();
  cors_data->set_range_supported();
  cors_data->set_length(2048);
  cors_data->SetDataOrigin(cors_same_origin_info);
  ASSERT_EQ(cors_data, url_index_->TryInsert(cors_data));

  cors_data_uncred->Use();
  cors_data_uncred->set_range_supported();
  cors_data_uncred->set_length(2048);
  cors_data_uncred->SetDataOrigin(cors_cross_origin_info);
  EXPECT_EQ(cors_data, url_index_->TryInsert(cors_data_uncred));
  EXPECT_TRUE(cors_data->CanAcceptDataFrom(cors_cross_origin_info));
  EXPECT_TRUE(cors_data->CanAcceptDataFrom(cors_same_origin_info));

  // 5. Disabling `kDisallowMixedOpaqueMediaResponses` restores legacy behavior.
  {
    base::test::ScopedFeatureList disable_mixed_opaque;
    disable_mixed_opaque.InitAndDisableFeature(
        media::kDisallowMixedOpaqueMediaResponses);
    EXPECT_TRUE(cred_sw->CanAcceptDataFrom(
        {.origin = secret_url,
         .is_cors_cross_origin = true,
         .was_fetched_via_service_worker = true,
         .is_unverified_opaque_service_worker_response = true,
         .request_include_credentials = false}));
    EXPECT_TRUE(uncred_sw->CanAcceptDataFrom(
        {.origin = secret_url,
         .is_cors_cross_origin = true,
         .was_fetched_via_service_worker = true,
         .is_unverified_opaque_service_worker_response = false,
         .request_include_credentials = true}));
  }
}

TEST_F(UrlIndexTest, FrameOriginPolicyIsolation) {
  const KURL url("https://example.com/resource.ts");

  scoped_refptr<UrlData> allow = url_index_->GetByUrl(
      url, UrlData::CORS_UNSPECIFIED, UrlData::kNormal, security_origin_,
      media::DataSource::EncodingMode::kIdentity,
      UrlData::ServiceWorkerMode::kAllow,
      media::DataSource::FrameOriginPolicy::kAllow);
  allow->Use();
  allow->set_range_supported();
  allow->SetDataOrigin({.origin = url});
  ASSERT_EQ(allow, url_index_->TryInsert(allow));

  // A `kBlock` lookup must not reuse a cached `kAllow` entry for the same URL.
  scoped_refptr<UrlData> block = url_index_->GetByUrl(
      url, UrlData::CORS_UNSPECIFIED, UrlData::kNormal, security_origin_,
      media::DataSource::EncodingMode::kIdentity,
      UrlData::ServiceWorkerMode::kAllow,
      media::DataSource::FrameOriginPolicy::kBlock);
  EXPECT_NE(allow, block);
  EXPECT_EQ(block->frame_origin_policy(),
            media::DataSource::FrameOriginPolicy::kBlock);

  scoped_refptr<UrlData> block_redirects = url_index_->GetByUrl(
      url, UrlData::CORS_UNSPECIFIED, UrlData::kNormal, security_origin_,
      media::DataSource::EncodingMode::kIdentity,
      UrlData::ServiceWorkerMode::kAllow,
      media::DataSource::FrameOriginPolicy::kBlockCrossOriginRedirects);
  EXPECT_NE(allow, block_redirects);
  EXPECT_NE(block, block_redirects);
  EXPECT_EQ(block_redirects->frame_origin_policy(),
            media::DataSource::FrameOriginPolicy::kBlockCrossOriginRedirects);
}

}  // namespace blink
