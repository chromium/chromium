// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/filters/hls_network_access_impl.h"

#include <optional>

#include "base/barrier_closure.h"
#include "base/compiler_specific.h"
#include "base/functional/callback_helpers.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "media/base/media_switches.h"
#include "media/base/test_helpers.h"
#include "media/filters/hls_rendition_impl.h"
#include "media/filters/hls_test_helpers.h"

namespace media {

namespace {

enum class InitMode {
  kPresent,
  kAbsent,
};

class TestDataSourceFactory : public MockDataSourceFactory {
 public:
  explicit TestDataSourceFactory(base::OnceClosure on_destroy)
      : on_destroy_(std::move(on_destroy)) {}
  ~TestDataSourceFactory() override { std::move(on_destroy_).Run(); }

 private:
  base::OnceClosure on_destroy_;
};

}  // namespace

using testing::_;
using testing::Return;

class HlsNetworkAccessImplUnittest : public testing::Test {
 public:
  ~HlsNetworkAccessImplUnittest() override = default;
  HlsNetworkAccessImplUnittest() { RecreateImpl(); }

  void RecreateImpl(url::Origin frame_origin =
                        url::Origin::Create(GURL("https://example.com"))) {
    if (network_access_) {
      factory_ = nullptr;
      network_access_.reset();
      ASSERT_TRUE(factory_destroyed_->Wait());
    }
    factory_destroyed_.emplace();
    auto factory = std::make_unique<TestDataSourceFactory>(
        factory_destroyed_->GetCallback());
    factory_ = factory.get();
    base::SequenceBound<HlsDataSourceProviderImpl> dsp(
        task_environment_.GetMainThreadTaskRunner(), std::move(factory));
    network_access_ = std::make_unique<HlsNetworkAccessImpl>(
        std::move(dsp), std::move(frame_origin));
  }

  void TearDown() override {
    factory_ = nullptr;
    network_access_.reset();
    ASSERT_TRUE(factory_destroyed_->Wait());
  }

  std::optional<hls::types::ByteRange> ByteRangeFromTuple(
      std::optional<std::tuple<uint64_t, uint64_t>> tuple) {
    if (tuple.has_value()) {
      return hls::types::ByteRange::Validate(std::get<0>(*tuple),
                                             std::get<1>(*tuple));
    }
    return std::nullopt;
  }

  scoped_refptr<hls::MediaSegment> MakeSegment(
      std::optional<std::tuple<uint64_t, uint64_t>> byte_range,
      std::optional<std::tuple<uint64_t, uint64_t>> init_br,
      InitMode init_mode = InitMode::kAbsent,
      std::optional<std::string> key_location = std::nullopt) {
    scoped_refptr<hls::MediaSegment::InitializationSegment> init = nullptr;
    scoped_refptr<hls::MediaSegment::EncryptionData> enc_data = nullptr;
    if (init_mode == InitMode::kPresent) {
      init = base::MakeRefCounted<hls::MediaSegment::InitializationSegment>(
          GURL("https://foo.com"), ByteRangeFromTuple(init_br));
    }
    auto manifest_uri = GURL("https://example.com/manifest.m3u8");
    auto resource_uri = GURL("https://example.com/content.mp4");
    if (key_location.has_value()) {
      auto key_uri = GURL(*key_location);
      enc_data = base::MakeRefCounted<hls::MediaSegment::EncryptionData>(
          GURL(*key_location), hls::XKeyTagMethod::kAES128,
          hls::XKeyTagKeyFormat::kIdentity, std::make_tuple(0, 0));
    }
    return base::MakeRefCounted<hls::MediaSegment>(
        base::Seconds(1), 0, 0, resource_uri, url::Origin::Create(manifest_uri),
        std::move(init), std::move(enc_data), ByteRangeFromTuple(byte_range),
        std::nullopt, false, false, init_mode == InitMode::kPresent, false,
        std::nullopt);
  }

 protected:
  base::test::TaskEnvironment task_environment_;
  std::unique_ptr<HlsNetworkAccessImpl> network_access_;
  raw_ptr<MockDataSourceFactory> factory_;
  std::optional<base::test::TestFuture<void>> factory_destroyed_;
};

TEST_F(HlsNetworkAccessImplUnittest, TestReadSmallManifest) {
  // Expect a read from 0-16k, but the manifest is only 800. A second read
  // happens to confirm nothing left.
  factory_->AddReadExpectation(0, 16384, 800);
  factory_->AddReadExpectation(800, 16384, 0);

  base::test::TestFuture<HlsDataSourceProvider::ReadResult> future;
  network_access_->ReadManifest(
      GURL("https://example.com"), future.GetCallback(),
      DataSource::FrameOriginPolicy::kBlockCrossOriginRedirects);
  auto result = future.Take();
  ASSERT_TRUE(result.has_value());
  auto stream = std::move(result).value();
  ASSERT_EQ(stream->read_position(), 800lu);
  ASSERT_EQ(stream->buffer_size(), 800lu);
  ASSERT_EQ(stream->max_read_position(), std::nullopt);
  ASSERT_FALSE(stream->CanReadMore());
}

TEST_F(HlsNetworkAccessImplUnittest, TestReadLargeManifest) {
  // Expect a read from 0-16k, and the manifest is 20k..
  factory_->AddReadExpectation(0, 16384, 16384);
  factory_->AddReadExpectation(16384, 16384, 3616);
  factory_->AddReadExpectation(20000, 16384, 0);

  base::test::TestFuture<HlsDataSourceProvider::ReadResult> future;
  network_access_->ReadManifest(
      GURL("https://example.com"), future.GetCallback(),
      DataSource::FrameOriginPolicy::kBlockCrossOriginRedirects);
  auto result = future.Take();
  ASSERT_TRUE(result.has_value());
  auto stream = std::move(result).value();
  ASSERT_EQ(stream->read_position(), 20000lu);
  ASSERT_EQ(stream->buffer_size(), 20000lu);
  ASSERT_EQ(stream->max_read_position(), std::nullopt);
  ASSERT_FALSE(stream->CanReadMore());
}

TEST_F(HlsNetworkAccessImplUnittest, TestReadSimpleSegment) {
  auto segment = MakeSegment(std::nullopt, std::nullopt);

  // the whole stream is short, so only two reads.
  factory_->AddReadExpectation(0, 16384, 1000);
  factory_->AddReadExpectation(1000, 16384, 0);

  base::test::TestFuture<HlsDataSourceProvider::ReadResult> future;
  network_access_->ReadMediaSegment(*segment, /*read_chunked=*/false,
                                    /*include_init_segment=*/true,
                                    future.GetCallback());
  auto result = future.Take();
  ASSERT_TRUE(result.has_value());
  auto stream = std::move(result).value();
  ASSERT_EQ(stream->read_position(), 1000lu);
  ASSERT_EQ(stream->buffer_size(), 1000lu);
  ASSERT_EQ(stream->max_read_position(), std::nullopt);
  ASSERT_FALSE(stream->CanReadMore());
}

TEST_F(HlsNetworkAccessImplUnittest, TestReadLargerSegment) {
  auto segment = MakeSegment(std::nullopt, std::nullopt);
  // A longer stream may need more reads.
  factory_->AddReadExpectation(0, 16384, 16384);
  factory_->AddReadExpectation(16384, 16384, 16384);
  factory_->AddReadExpectation(32768, 16384, 16384);
  factory_->AddReadExpectation(49152, 16384, 1);
  factory_->AddReadExpectation(49153, 16384, 0);

  base::test::TestFuture<HlsDataSourceProvider::ReadResult> future;
  network_access_->ReadMediaSegment(*segment, /*read_chunked=*/false,
                                    /*include_init_segment=*/true,
                                    future.GetCallback());
  auto result = future.Take();
  ASSERT_TRUE(result.has_value());
  auto stream = std::move(result).value();
  ASSERT_EQ(stream->read_position(), 49153lu);
  ASSERT_EQ(stream->buffer_size(), 49153lu);
  ASSERT_EQ(stream->max_read_position(), std::nullopt);
  ASSERT_FALSE(stream->CanReadMore());
}

TEST_F(HlsNetworkAccessImplUnittest, TestReadSegmentWithInit) {
  // When there is an init segment, it'll make two requests each starting at 0
  // and then concatenate them
  auto segment = MakeSegment(std::nullopt, std::nullopt, InitMode::kPresent);
  ASSERT_TRUE(segment->GetInitializationSegment());
  const GURL& init_uri = segment->GetInitializationSegment()->GetUri();
  const GURL& media_uri = segment->GetUri();

  factory_->AddReadExpectation(init_uri, 0, 16384, 1000);
  factory_->AddReadExpectation(init_uri, 1000, 16384, 0);
  factory_->AddReadExpectation(media_uri, 0, 16384, 1000);
  factory_->AddReadExpectation(media_uri, 1000, 16384, 0);

  base::test::TestFuture<HlsDataSourceProvider::ReadResult> future;
  network_access_->ReadMediaSegment(*segment, /*read_chunked=*/false,
                                    /*include_init_segment=*/true,
                                    future.GetCallback());
  auto result = future.Take();
  ASSERT_TRUE(result.has_value());
  auto stream = std::move(result).value();
  ASSERT_EQ(stream->read_position(), 1000lu);
  ASSERT_EQ(stream->buffer_size(), 2000lu);
  ASSERT_EQ(stream->max_read_position(), std::nullopt);
  ASSERT_FALSE(stream->CanReadMore());
}

TEST_F(HlsNetworkAccessImplUnittest, TestReadLongerInitSegment) {
  auto segment = MakeSegment(std::nullopt, std::nullopt, InitMode::kPresent);
  ASSERT_TRUE(segment->GetInitializationSegment());
  const GURL& init_uri = segment->GetInitializationSegment()->GetUri();
  const GURL& media_uri = segment->GetUri();

  // When there is an init segment, it'll make two requests each starting at 0
  // and then concatenate them
  factory_->AddReadExpectation(init_uri, 0, 16384, 16384);
  factory_->AddReadExpectation(init_uri, 16384, 16384, 100);
  factory_->AddReadExpectation(init_uri, 16484, 16384, 0);
  factory_->AddReadExpectation(media_uri, 0, 16384, 1000);
  factory_->AddReadExpectation(media_uri, 1000, 16384, 0);

  base::test::TestFuture<HlsDataSourceProvider::ReadResult> future;
  network_access_->ReadMediaSegment(*segment, /*read_chunked=*/false,
                                    /*include_init_segment=*/true,
                                    future.GetCallback());
  auto result = future.Take();
  ASSERT_TRUE(result.has_value());
  auto stream = std::move(result).value();
  ASSERT_EQ(stream->read_position(), 1000lu);
  ASSERT_EQ(stream->buffer_size(), 17484lu);
  ASSERT_EQ(stream->max_read_position(), std::nullopt);
  ASSERT_FALSE(stream->CanReadMore());
}

TEST_F(HlsNetworkAccessImplUnittest, TestSegmentWithSmallRange) {
  auto segment = MakeSegment(std::make_tuple(100, 100), std::nullopt);
  // the whole stream is short, so only two reads.
  factory_->AddReadExpectation(100, 100, 100);

  base::test::TestFuture<HlsDataSourceProvider::ReadResult> future;
  network_access_->ReadMediaSegment(*segment, /*read_chunked=*/false,
                                    /*include_init_segment=*/true,
                                    future.GetCallback());
  auto result = future.Take();
  ASSERT_TRUE(result.has_value());
  auto stream = std::move(result).value();
  ASSERT_EQ(stream->read_position(), 200lu);
  ASSERT_EQ(stream->buffer_size(), 100lu);
  ASSERT_EQ(stream->max_read_position(), 200lu);
  ASSERT_FALSE(stream->CanReadMore());
}

TEST_F(HlsNetworkAccessImplUnittest, TestSegmentWithLargeRange) {
  auto segment = MakeSegment(std::make_tuple(100000, 100), std::nullopt);
  // the whole stream is short, so only two reads.
  factory_->AddReadExpectation(100, 16384, 16384);
  factory_->AddReadExpectation(16484, 16384, 16384);
  factory_->AddReadExpectation(32868, 16384, 16384);
  factory_->AddReadExpectation(49252, 16384, 16384);
  factory_->AddReadExpectation(65636, 16384, 16384);
  factory_->AddReadExpectation(82020, 16384, 16384);
  factory_->AddReadExpectation(98404, 1696, 1696);

  base::test::TestFuture<HlsDataSourceProvider::ReadResult> future;
  network_access_->ReadMediaSegment(*segment, /*read_chunked=*/false,
                                    /*include_init_segment=*/true,
                                    future.GetCallback());
  auto result = future.Take();
  ASSERT_TRUE(result.has_value());
  auto stream = std::move(result).value();
  ASSERT_EQ(stream->read_position(), 100100lu);
  ASSERT_EQ(stream->buffer_size(), 100000lu);
  ASSERT_EQ(stream->max_read_position(), 100100lu);
  ASSERT_FALSE(stream->CanReadMore());
}

TEST_F(HlsNetworkAccessImplUnittest, TestSegmentReadNoChunk) {
  auto segment = MakeSegment(std::nullopt, std::make_tuple(100000, 100),
                             InitMode::kPresent);

  const GURL init_uri("https://foo.com");
  const GURL media_uri("https://example.com/content.mp4");

  EXPECT_CALL(*factory_, Setup(_, init_uri, _, _))
      .WillOnce([](MockDataSource* mock, const GURL& uri, ...) {
        MockDataSourceFactory::ConfigureAsSuccess(mock, uri);
        EXPECT_CALL(*mock, Read(100, SpanSizeEq(16384), _))
            .WillOnce(base::test::RunOnceCallback<2>(100));
        EXPECT_CALL(*mock, Read(200, SpanSizeEq(16384), _))
            .WillOnce(base::test::RunOnceCallback<2>(0));
        EXPECT_CALL(*mock, WouldTaintOrigin())
            .WillRepeatedly(testing::Return(false));
      });

  EXPECT_CALL(*factory_, Setup(_, media_uri, _, _))
      .WillOnce([](MockDataSource* mock, const GURL& uri, ...) {
        MockDataSourceFactory::ConfigureAsSuccess(mock, uri);
        EXPECT_CALL(*mock, Read(0, SpanSizeEq(16384), _))
            .WillOnce(base::test::RunOnceCallback<2>(500));
        EXPECT_CALL(*mock, WouldTaintOrigin())
            .WillRepeatedly(testing::Return(false));
      });

  base::test::TestFuture<HlsDataSourceProvider::ReadResult> future;
  network_access_->ReadMediaSegment(*segment, /*read_chunked=*/true,
                                    /*include_init_segment=*/true,
                                    future.GetCallback());
  auto result = future.Take();
  ASSERT_TRUE(result.has_value());
  auto stream = std::move(result).value();
  ASSERT_EQ(stream->read_position(), 500lu);
  ASSERT_EQ(stream->buffer_size(), 16484lu);
  ASSERT_EQ(stream->max_read_position(), std::nullopt);
  ASSERT_TRUE(stream->CanReadMore());
}

TEST_F(HlsNetworkAccessImplUnittest, TestSegmentWithKey) {
  auto segment = MakeSegment(std::nullopt, std::nullopt, InitMode::kAbsent,
                             "https://example.com/enc.key");

  const GURL key_uri("https://example.com/enc.key");
  const GURL media_uri("https://example.com/content.mp4");

  EXPECT_CALL(*factory_, Setup(_, key_uri, _, _))
      .WillOnce([](MockDataSource* mock, const GURL& uri, ...) {
        MockDataSourceFactory::ConfigureAsSuccess(mock, uri);
        EXPECT_CALL(*mock, Read(0, SpanSizeEq(16384), _))
            .WillOnce(
                [](int64_t, base::span<uint8_t> data, DataSource::ReadCB cb) {
                  std::ranges::fill(data.first<16>(), 'x');
                  std::move(cb).Run(16);
                });
        EXPECT_CALL(*mock, Read(16, SpanSizeEq(16384), _))
            .WillOnce(base::test::RunOnceCallback<2>(0));
        EXPECT_CALL(*mock, WouldTaintOrigin())
            .WillRepeatedly(testing::Return(true));
      });

  // Then expect media content to be read.
  EXPECT_CALL(*factory_, Setup(_, media_uri, _, _)).Times(1);
  factory_->AddReadExpectation(media_uri, 0, 16384, 1000);
  factory_->AddReadExpectation(media_uri, 1000, 16384, 0);

  ASSERT_NE(segment->GetEncryptionData(), nullptr);
  ASSERT_TRUE(segment->GetEncryptionData()->NeedsKeyFetch());
  base::test::TestFuture<HlsDataSourceProvider::ReadResult> future;
  network_access_->ReadMediaSegment(*segment, /*read_chunked=*/false,
                                    /*include_init_segment=*/true,
                                    future.GetCallback());
  auto result = future.Take();
  ASSERT_TRUE(result.has_value());
  auto stream = std::move(result).value();
  ASSERT_EQ(stream->read_position(), 1000lu);
  ASSERT_EQ(stream->buffer_size(), 1000lu);
  ASSERT_EQ(stream->max_read_position(), std::nullopt);
  ASSERT_FALSE(stream->CanReadMore());
  ASSERT_NE(segment->GetEncryptionData(), nullptr);
  ASSERT_FALSE(segment->GetEncryptionData()->NeedsKeyFetch());
}

TEST_F(HlsNetworkAccessImplUnittest, TestSegmentWithCORSKey) {
  auto segment = MakeSegment(std::nullopt, std::nullopt, InitMode::kAbsent,
                             "https://example.net/enc.key");

  const GURL key_uri("https://example.net/enc.key");
  const GURL media_uri("https://example.com/content.mp4");

  EXPECT_CALL(*factory_, Setup(_, key_uri, _, _))
      .WillOnce([](MockDataSource* mock, const GURL& uri, ...) {
        MockDataSourceFactory::ConfigureAsSuccess(mock, uri);
        EXPECT_CALL(*mock, Read(0, SpanSizeEq(16384), _))
            .WillOnce(
                [](int64_t, base::span<uint8_t> data, DataSource::ReadCB cb) {
                  std::ranges::fill(data.first<16>(), 'x');
                  std::move(cb).Run(16);
                });
        EXPECT_CALL(*mock, Read(16, SpanSizeEq(16384), _))
            .WillOnce(base::test::RunOnceCallback<2>(0));
        EXPECT_CALL(*mock, WouldTaintOrigin())
            .WillRepeatedly(testing::Return(true));
      });

  // Then expect media content to be read.
  EXPECT_CALL(*factory_, Setup(_, media_uri, _, _)).Times(1);
  factory_->AddReadExpectation(media_uri, 0, 16384, 1000);
  factory_->AddReadExpectation(media_uri, 1000, 16384, 0);

  ASSERT_NE(segment->GetEncryptionData(), nullptr);
  ASSERT_TRUE(segment->GetEncryptionData()->NeedsKeyFetch());
  base::test::TestFuture<HlsDataSourceProvider::ReadResult> future;
  network_access_->ReadMediaSegment(*segment, /*read_chunked=*/false,
                                    /*include_init_segment=*/true,
                                    future.GetCallback());
  // The key was hosted on example.net while the manifest is hosted on
  // example.com. The example.net request did not provide an
  // Access-Control-Allow-Origin header in its request, so the use of the key is
  // blocked, and the segment cannot be decrypted.
  ASSERT_FALSE(future.Take().has_value());
}

TEST_F(HlsNetworkAccessImplUnittest, SegmentWithRedirectedManifest) {
  // The manifest, segment, and key are all hosted on https://example.com.
  // The manifest request triggers a redirect to a https://example.net
  auto segment = MakeSegment(std::nullopt, std::nullopt, InitMode::kAbsent,
                             "https://example.com/enc.key");

  const GURL key_uri("https://example.com/enc.key");
  const GURL media_uri("https://example.com/content.mp4");

  EXPECT_CALL(*factory_, Setup(_, key_uri, _, _))
      .WillOnce([](MockDataSource* mock, const GURL& uri, ...) {
        MockDataSourceFactory::ConfigureAsSuccess(mock, uri);
        EXPECT_CALL(*mock, Read(0, SpanSizeEq(16384), _))
            .WillOnce(
                [](int64_t, base::span<uint8_t> data, DataSource::ReadCB cb) {
                  std::ranges::fill(data.first<16>(), 'x');
                  std::move(cb).Run(16);
                });
        EXPECT_CALL(*mock, Read(16, SpanSizeEq(16384), _))
            .WillOnce(base::test::RunOnceCallback<2>(0));
        EXPECT_CALL(*mock, WouldTaintOrigin())
            .WillRepeatedly(testing::Return(false));
      });

  EXPECT_CALL(*factory_, Setup(_, media_uri, _, _))
      .WillOnce([](MockDataSource* mock, const GURL& uri, ...) {
        const GURL redirected_media_uri("https://example.net/content.mp4");
        MockDataSourceFactory::ConfigureAsRedirect(mock, redirected_media_uri);
        // The redirected data source will be read.
        EXPECT_CALL(*mock, Read(0, SpanSizeEq(16384), _))
            .WillOnce(base::test::RunOnceCallback<2>(1000));
        EXPECT_CALL(*mock, Read(1000, SpanSizeEq(16384), _))
            .WillOnce(base::test::RunOnceCallback<2>(0));
        EXPECT_CALL(*mock, WouldTaintOrigin())
            .WillRepeatedly(testing::Return(true));
      });

  ASSERT_NE(segment->GetEncryptionData(), nullptr);
  ASSERT_TRUE(segment->GetEncryptionData()->NeedsKeyFetch());

  base::test::TestFuture<HlsDataSourceProvider::ReadResult> future;
  network_access_->ReadMediaSegment(*segment, /*read_chunked=*/false,
                                    /*include_init_segment=*/true,
                                    future.GetCallback());
  // The media data was not hosted on the same origin as the manifest, and had
  // origin tainting. This is unacceptable for security reasons.
  ASSERT_FALSE(future.Take().has_value());
}

TEST_F(HlsNetworkAccessImplUnittest, TestSegmentWithRedirectionKey) {
  auto segment = MakeSegment(std::nullopt, std::nullopt, InitMode::kAbsent,
                             "https://example.com/enc.key");

  const GURL key_uri("https://example.com/enc.key");
  const GURL redirected_key_uri("https://crypto-r-us.net/enc.key");
  const GURL media_uri("https://example.com/content.mp4");

  EXPECT_CALL(*factory_, Setup(_, key_uri, _, _))
      .WillOnce([redirected_key_uri](MockDataSource* mock, const GURL& uri,
                                     ...) {
        MockDataSourceFactory::ConfigureAsRedirect(mock, redirected_key_uri);
        EXPECT_CALL(*mock, Read(0, SpanSizeEq(16384), _))
            .WillOnce(
                [](int64_t, base::span<uint8_t> data, DataSource::ReadCB cb) {
                  std::ranges::fill(data.first<16>(), 'x');
                  std::move(cb).Run(16);
                });
        EXPECT_CALL(*mock, Read(16, SpanSizeEq(16384), _))
            .WillOnce(base::test::RunOnceCallback<2>(0));
        // It redirects to crypto-r-us.net, which taints origin.
        EXPECT_CALL(*mock, WouldTaintOrigin())
            .WillRepeatedly(testing::Return(true));
      });

  // Then expect media content to be read.
  EXPECT_CALL(*factory_, Setup(_, media_uri, _, _)).Times(1);
  factory_->AddReadExpectation(media_uri, 0, 16384, 1000);
  factory_->AddReadExpectation(media_uri, 1000, 16384, 0);

  ASSERT_NE(segment->GetEncryptionData(), nullptr);
  ASSERT_TRUE(segment->GetEncryptionData()->NeedsKeyFetch());
  base::test::TestFuture<HlsDataSourceProvider::ReadResult> future;
  network_access_->ReadMediaSegment(*segment, /*read_chunked=*/false,
                                    /*include_init_segment=*/true,
                                    future.GetCallback());
  // The key was hosted on example.com but performed a redirect. After
  // redirection, the request did not present an Access-Control-Allow-Origin
  // header, so the use of the key is blocked, and the segment cannot be
  // decrypted.
  ASSERT_FALSE(future.Take().has_value());
}

TEST_F(HlsNetworkAccessImplUnittest, TestReadManifestAllowsGzip) {
  factory_->AddReadExpectation(0, 16384, 800);
  factory_->AddReadExpectation(800, 16384, 0);

  EXPECT_CALL(*factory_, Setup(_, GURL("https://example.com/manifest.m3u8"),
                               DataSource::CacheMode::kBypassCache,
                               DataSource::EncodingMode::kAllowGzip))
      .Times(1);

  base::test::TestFuture<HlsDataSourceProvider::ReadResult> future;
  network_access_->ReadManifest(
      GURL("https://example.com/manifest.m3u8"), future.GetCallback(),
      DataSource::FrameOriginPolicy::kBlockCrossOriginRedirects);
  ASSERT_TRUE(future.Take().has_value());
}

TEST_F(HlsNetworkAccessImplUnittest, TestReadKeyDisallowsGzip) {
  auto segment = MakeSegment(std::nullopt, std::nullopt, InitMode::kAbsent,
                             "https://example.com/enc.key");

  const GURL key_uri("https://example.com/enc.key");
  const GURL media_uri("https://example.com/content.mp4");

  EXPECT_CALL(*factory_, Setup(_, key_uri, DataSource::CacheMode::kHitCache,
                               DataSource::EncodingMode::kIdentity))
      .WillOnce([](MockDataSource* mock, const GURL& uri, ...) {
        MockDataSourceFactory::ConfigureAsSuccess(mock, uri);
        EXPECT_CALL(*mock, Read(0, SpanSizeEq(16384), _))
            .WillOnce(
                [](int64_t, base::span<uint8_t> data, DataSource::ReadCB cb) {
                  std::ranges::fill(data.first<16>(), 'x');
                  std::move(cb).Run(16);
                });
        EXPECT_CALL(*mock, Read(16, SpanSizeEq(16384), _))
            .WillOnce(base::test::RunOnceCallback<2>(0));
        EXPECT_CALL(*mock, WouldTaintOrigin())
            .WillRepeatedly(testing::Return(true));
      });

  EXPECT_CALL(*factory_, Setup(_, media_uri, DataSource::CacheMode::kHitCache,
                               DataSource::EncodingMode::kIdentity))
      .Times(1);

  factory_->AddReadExpectation(media_uri, 0, 16384, 1000);
  factory_->AddReadExpectation(media_uri, 1000, 16384, 0);

  ASSERT_NE(segment->GetEncryptionData(), nullptr);
  ASSERT_TRUE(segment->GetEncryptionData()->NeedsKeyFetch());
  base::test::TestFuture<HlsDataSourceProvider::ReadResult> future;
  network_access_->ReadMediaSegment(*segment, /*read_chunked=*/false,
                                    /*include_init_segment=*/true,
                                    future.GetCallback());
  ASSERT_TRUE(future.Take().has_value());
}

TEST_F(HlsNetworkAccessImplUnittest, TestSegmentReadInitConnectionFailure) {
  auto segment =
      MakeSegment(std::nullopt, std::make_tuple(100, 100), InitMode::kPresent);

  const GURL init_uri("https://foo.com");
  const GURL media_uri("https://example.com/content.mp4");

  // Init segment fails to connect
  EXPECT_CALL(*factory_, Setup(_, init_uri, _, _))
      .WillOnce([](MockDataSource* mock, const GURL& uri, ...) {
        MockDataSourceFactory::ConfigureAsFailure(mock);
      });

  // Media segment succeeds to connect, and we mock its read.
  // Even if Init fails, Media might still be created and read in parallel.
  EXPECT_CALL(*factory_, Setup(_, media_uri, _, _))
      .WillOnce([](MockDataSource* mock, const GURL& uri, ...) {
        MockDataSourceFactory::ConfigureAsSuccess(mock, uri);
        EXPECT_CALL(*mock, Read(0, SpanSizeEq(16384), _))
            .WillOnce(base::test::RunOnceCallback<2>(500));
        EXPECT_CALL(*mock, WouldTaintOrigin())
            .WillRepeatedly(testing::Return(false));
      });

  base::test::TestFuture<HlsDataSourceProvider::ReadResult> future;
  network_access_->ReadMediaSegment(*segment, /*read_chunked=*/true,
                                    /*include_init_segment=*/true,
                                    future.GetCallback());
  auto result = future.Take();
  EXPECT_FALSE(result.has_value());
  EXPECT_EQ(std::move(result).error().code(),
            HlsDemuxerStatus::Codes::kNetworkReadStopped);
}

TEST_F(HlsNetworkAccessImplUnittest, TestSegmentReadMediaReadFailure) {
  auto segment =
      MakeSegment(std::nullopt, std::make_tuple(100, 100), InitMode::kPresent);

  const GURL init_uri("https://foo.com");
  const GURL media_uri("https://example.com/content.mp4");

  // Init segment succeeds
  EXPECT_CALL(*factory_, Setup(_, init_uri, _, _))
      .WillOnce([](MockDataSource* mock, const GURL& uri, ...) {
        MockDataSourceFactory::ConfigureAsSuccess(mock, uri);
        EXPECT_CALL(*mock, Read(100, SpanSizeEq(100), _))
            .WillOnce(base::test::RunOnceCallback<2>(100));
        EXPECT_CALL(*mock, WouldTaintOrigin())
            .WillRepeatedly(testing::Return(false));
      });

  // Media segment fails read
  EXPECT_CALL(*factory_, Setup(_, media_uri, _, _))
      .WillOnce([](MockDataSource* mock, const GURL& uri, ...) {
        MockDataSourceFactory::ConfigureAsSuccess(mock, uri);
        EXPECT_CALL(*mock, Read(0, SpanSizeEq(16384), _))
            .WillOnce(base::test::RunOnceCallback<2>(DataSource::kReadError));
        EXPECT_CALL(*mock, WouldTaintOrigin())
            .WillRepeatedly(testing::Return(false));
      });

  base::test::TestFuture<HlsDataSourceProvider::ReadResult> future;
  network_access_->ReadMediaSegment(*segment, /*read_chunked=*/true,
                                    /*include_init_segment=*/true,
                                    future.GetCallback());
  auto result = future.Take();
  EXPECT_FALSE(result.has_value());
  EXPECT_EQ(std::move(result).error().code(),
            HlsDemuxerStatus::Codes::kNetworkReadError);
}

TEST_F(HlsNetworkAccessImplUnittest,
       TestSegmentReadInitReadFailureMediaSucceeds) {
  auto segment =
      MakeSegment(std::nullopt, std::make_tuple(100, 100), InitMode::kPresent);

  const GURL init_uri("https://foo.com");
  const GURL media_uri("https://example.com/content.mp4");

  // Init segment fails read
  EXPECT_CALL(*factory_, Setup(_, init_uri, _, _))
      .WillOnce([](MockDataSource* mock, const GURL& uri, ...) {
        MockDataSourceFactory::ConfigureAsSuccess(mock, uri);
        EXPECT_CALL(*mock, Read(100, SpanSizeEq(100), _))
            .WillOnce(base::test::RunOnceCallback<2>(DataSource::kReadError));
        EXPECT_CALL(*mock, WouldTaintOrigin())
            .WillRepeatedly(testing::Return(false));
      });

  // Media segment succeeds
  EXPECT_CALL(*factory_, Setup(_, media_uri, _, _))
      .WillOnce([](MockDataSource* mock, const GURL& uri, ...) {
        MockDataSourceFactory::ConfigureAsSuccess(mock, uri);
        EXPECT_CALL(*mock, Read(0, SpanSizeEq(16384), _))
            .WillOnce(base::test::RunOnceCallback<2>(500));
        EXPECT_CALL(*mock, WouldTaintOrigin())
            .WillRepeatedly(testing::Return(false));
      });

  base::test::TestFuture<HlsDataSourceProvider::ReadResult> future;
  network_access_->ReadMediaSegment(*segment, /*read_chunked=*/true,
                                    /*include_init_segment=*/true,
                                    future.GetCallback());
  auto result = future.Take();
  EXPECT_FALSE(result.has_value());
  EXPECT_EQ(std::move(result).error().code(),
            HlsDemuxerStatus::Codes::kNetworkReadError);
}

TEST_F(HlsNetworkAccessImplUnittest, TestSegmentReadKeyFailure) {
  auto segment = MakeSegment(std::nullopt, std::nullopt, InitMode::kAbsent,
                             "https://example.com/enc.key");

  const GURL key_uri("https://example.com/enc.key");
  const GURL media_uri("https://example.com/content.mp4");

  // Key segment fails read
  EXPECT_CALL(*factory_, Setup(_, key_uri, _, _))
      .WillOnce([](MockDataSource* mock, const GURL& uri, ...) {
        MockDataSourceFactory::ConfigureAsSuccess(mock, uri);
        EXPECT_CALL(*mock, Read(0, SpanSizeEq(16384), _))
            .WillOnce(base::test::RunOnceCallback<2>(DataSource::kReadError));
        EXPECT_CALL(*mock, WouldTaintOrigin())
            .WillRepeatedly(testing::Return(false));
      });

  // Media segment succeeds (but it might be aborted/ignored after key fails)
  // Actually, they start in parallel. Key and Media.
  EXPECT_CALL(*factory_, Setup(_, media_uri, _, _))
      .WillOnce([](MockDataSource* mock, const GURL& uri, ...) {
        MockDataSourceFactory::ConfigureAsSuccess(mock, uri);
        EXPECT_CALL(*mock, Read(0, SpanSizeEq(16384), _))
            .WillOnce(base::test::RunOnceCallback<2>(500));
        EXPECT_CALL(*mock, WouldTaintOrigin())
            .WillRepeatedly(testing::Return(false));
      });

  base::test::TestFuture<HlsDataSourceProvider::ReadResult> future;
  network_access_->ReadMediaSegment(*segment, /*read_chunked=*/true,
                                    /*include_init_segment=*/true,
                                    future.GetCallback());
  auto result = future.Take();
  EXPECT_FALSE(result.has_value());
  EXPECT_EQ(std::move(result).error().code(),
            HlsDemuxerStatus::Codes::kNetworkReadError);
}

TEST_F(HlsNetworkAccessImplUnittest, TestSegmentReadKeyFailureLater) {
  auto segment = MakeSegment(std::nullopt, std::make_tuple(100, 100),
                             InitMode::kPresent, "https://example.com/enc.key");

  const GURL init_uri("https://foo.com");
  const GURL media_uri("https://example.com/content.mp4");
  const GURL key_uri("https://example.com/enc.key");

  DataSource::ReadCB key_read_cb;
  base::RunLoop reads_started;
  base::RepeatingClosure read_barrier =
      base::BarrierClosure(3, reads_started.QuitClosure());

  // Key segment Setup. It will capture the ReadCB and NOT run it immediately.
  EXPECT_CALL(*factory_, Setup(_, key_uri, _, _))
      .WillOnce([&](MockDataSource* mock, const GURL& uri, ...) {
        MockDataSourceFactory::ConfigureAsSuccess(mock, uri);
        EXPECT_CALL(*mock, Read(0, SpanSizeEq(16384), _))
            .WillOnce([&](int64_t, base::span<uint8_t>, DataSource::ReadCB cb) {
              key_read_cb = std::move(cb);
              read_barrier.Run();
            });
        EXPECT_CALL(*mock, WouldTaintOrigin())
            .WillRepeatedly(testing::Return(false));
      });

  // Init segment Setup. Succeeds synchronously.
  EXPECT_CALL(*factory_, Setup(_, init_uri, _, _))
      .WillOnce([&](MockDataSource* mock, const GURL& uri, ...) {
        MockDataSourceFactory::ConfigureAsSuccess(mock, uri);
        EXPECT_CALL(*mock, Read(100, SpanSizeEq(100), _))
            .WillOnce([&](int64_t, base::span<uint8_t>, DataSource::ReadCB cb) {
              std::move(cb).Run(100);
              read_barrier.Run();
            });
        EXPECT_CALL(*mock, WouldTaintOrigin())
            .WillRepeatedly(testing::Return(false));
      });

  // Media segment Setup. Succeeds synchronously.
  EXPECT_CALL(*factory_, Setup(_, media_uri, _, _))
      .WillOnce([&](MockDataSource* mock, const GURL& uri, ...) {
        MockDataSourceFactory::ConfigureAsSuccess(mock, uri);
        EXPECT_CALL(*mock, Read(0, SpanSizeEq(16384), _))
            .WillOnce([&](int64_t, base::span<uint8_t>, DataSource::ReadCB cb) {
              std::move(cb).Run(500);
              read_barrier.Run();
            });
        EXPECT_CALL(*mock, WouldTaintOrigin())
            .WillRepeatedly(testing::Return(false));
      });

  base::test::TestFuture<HlsDataSourceProvider::ReadResult> future;
  network_access_->ReadMediaSegment(*segment, /*read_chunked=*/true,
                                    /*include_init_segment=*/true,
                                    future.GetCallback());

  // Wait for Key Setup (capturing callback) and Init/Media reads to run, then
  // flush the posted Init/Media completion callbacks on the main task runner.
  reads_started.Run();
  base::RunLoop pending_callbacks;
  task_environment_.GetMainThreadTaskRunner()->PostTask(
      FROM_HERE, pending_callbacks.QuitClosure());
  pending_callbacks.Run();

  // The overall callback should NOT have run yet because Key is still pending.
  EXPECT_FALSE(future.IsReady());
  ASSERT_TRUE(key_read_cb);

  // Now fail the key read and wait for the overall callback.
  std::move(key_read_cb).Run(DataSource::kReadError);
  auto result = future.Take();
  EXPECT_FALSE(result.has_value());
  EXPECT_EQ(std::move(result).error().code(),
            HlsDemuxerStatus::Codes::kNetworkReadError);
}

TEST_F(HlsNetworkAccessImplUnittest,
       RejectsSameOriginOpaqueServiceWorkerSubstitution) {
  auto segment = MakeSegment(std::nullopt, std::nullopt);
  const GURL media_uri("https://example.com/content.mp4");
  const GURL private_uri("https://example.com/private.bin");

  EXPECT_CALL(*factory_, Setup(_, media_uri, _, _))
      .WillOnce([private_uri](MockDataSource* mock, const GURL& uri, ...) {
        MockDataSourceFactory::ConfigureAsSuccess(mock, uri);
        ON_CALL(*mock, WouldTaintOrigin()).WillByDefault(Return(true));
        ON_CALL(*mock, GetUrlDataOrigin()).WillByDefault(Return(private_uri));
        ON_CALL(*mock, HasOpaqueServiceWorkerSubstitution())
            .WillByDefault(Return(true));
        EXPECT_CALL(*mock, Read(_, _, _)).Times(0);
      });

  base::test::TestFuture<HlsDataSourceProvider::ReadResult> future;
  network_access_->ReadMediaSegment(*segment, /*read_chunked=*/false,
                                    /*include_init_segment=*/true,
                                    future.GetCallback());
  auto result = future.Take();
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(std::move(result).error().code(),
            HlsDemuxerStatus::Codes::kNetworkReadStopped);
}

TEST_F(HlsNetworkAccessImplUnittest,
       TestSegmentReadKeyFailureWaitsForMediaSegment) {
  auto segment = MakeSegment(std::nullopt, std::nullopt, InitMode::kAbsent,
                             "https://example.net/enc.key");

  const GURL key_uri("https://example.net/enc.key");
  const GURL media_uri("https://example.com/content.mp4");

  base::test::TestFuture<void> key_settled;
  base::test::TestFuture<base::OnceCallback<void(bool)>> media_init_future;

  // Cross-origin key fails immediately (e.g. non-2xx, ORB, or CORP).
  EXPECT_CALL(*factory_, Setup(_, key_uri, _, _))
      .WillOnce([&](MockDataSource* mock, const GURL& uri, ...) {
        MockDataSourceFactory::ConfigureAsFailure(mock);
        EXPECT_CALL(*mock, Initialize(_))
            .WillOnce([&](base::OnceCallback<void(bool)> cb) {
              std::move(cb).Run(false);
              task_environment_.GetMainThreadTaskRunner()->PostTaskAndReply(
                  FROM_HERE, base::DoNothing(), key_settled.GetCallback());
            });
      });

  // Media segment stays pending until explicitly answered.
  EXPECT_CALL(*factory_, Setup(_, media_uri, _, _))
      .WillOnce([&](MockDataSource* mock, const GURL& uri, ...) {
        MockDataSourceFactory::ConfigureAsSuccess(mock, uri);
        EXPECT_CALL(*mock, Initialize(_))
            .WillOnce([&](base::OnceCallback<void(bool)> cb) {
              media_init_future.SetValue(std::move(cb));
            });
        EXPECT_CALL(*mock, Read(0, SpanSizeEq(16384), _))
            .WillOnce(base::test::RunOnceCallback<2>(500));
        EXPECT_CALL(*mock, Read(500, SpanSizeEq(16384), _))
            .WillOnce(base::test::RunOnceCallback<2>(0));
      });

  base::test::TestFuture<HlsDataSourceProvider::ReadResult> result_future;
  network_access_->ReadMediaSegment(*segment, /*read_chunked=*/false,
                                    /*include_init_segment=*/true,
                                    result_future.GetCallback());

  ASSERT_TRUE(key_settled.Wait());
  auto media_init_cb = media_init_future.Take();
  EXPECT_FALSE(result_future.IsReady());

  std::move(media_init_cb).Run(true);
  auto result = result_future.Take();
  EXPECT_FALSE(result.has_value());
  EXPECT_EQ(std::move(result).error().code(),
            HlsDemuxerStatus::Codes::kNetworkReadStopped);
}

TEST_F(HlsNetworkAccessImplUnittest,
       TestSegmentReadTaintedKeySuccessWaitsForMediaSegment) {
  auto segment = MakeSegment(std::nullopt, std::nullopt, InitMode::kAbsent,
                             "https://example.net/enc.key");

  const GURL key_uri("https://example.net/enc.key");
  const GURL media_uri("https://example.com/content.mp4");

  base::test::TestFuture<void> key_settled;
  base::test::TestFuture<base::OnceCallback<void(bool)>> media_init_future;

  // Cross-origin tainted key succeeds immediately.
  EXPECT_CALL(*factory_, Setup(_, key_uri, _, _))
      .WillOnce([&](MockDataSource* mock, const GURL& uri, ...) {
        MockDataSourceFactory::ConfigureAsSuccess(mock, uri);
        EXPECT_CALL(*mock, Read(0, SpanSizeEq(16384), _))
            .WillOnce(
                [](int64_t, base::span<uint8_t> data, DataSource::ReadCB cb) {
                  std::ranges::fill(data.first<16>(), 'x');
                  std::move(cb).Run(16);
                });
        EXPECT_CALL(*mock, Read(16, SpanSizeEq(16384), _))
            .WillOnce([&](int64_t, base::span<uint8_t>, DataSource::ReadCB cb) {
              std::move(cb).Run(0);
              task_environment_.GetMainThreadTaskRunner()->PostTask(
                  FROM_HERE, key_settled.GetCallback());
            });
        EXPECT_CALL(*mock, WouldTaintOrigin())
            .WillRepeatedly(testing::Return(true));
      });

  // Media segment stays pending until explicitly answered.
  EXPECT_CALL(*factory_, Setup(_, media_uri, _, _))
      .WillOnce([&](MockDataSource* mock, const GURL& uri, ...) {
        MockDataSourceFactory::ConfigureAsSuccess(mock, uri);
        EXPECT_CALL(*mock, Initialize(_))
            .WillOnce([&](base::OnceCallback<void(bool)> cb) {
              media_init_future.SetValue(std::move(cb));
            });
        EXPECT_CALL(*mock, Read(0, SpanSizeEq(16384), _))
            .WillOnce(base::test::RunOnceCallback<2>(500));
        EXPECT_CALL(*mock, Read(500, SpanSizeEq(16384), _))
            .WillOnce(base::test::RunOnceCallback<2>(0));
      });

  base::test::TestFuture<HlsDataSourceProvider::ReadResult> result_future;
  network_access_->ReadMediaSegment(*segment, /*read_chunked=*/false,
                                    /*include_init_segment=*/true,
                                    result_future.GetCallback());

  ASSERT_TRUE(key_settled.Wait());
  auto media_init_cb = media_init_future.Take();
  EXPECT_FALSE(result_future.IsReady());

  std::move(media_init_cb).Run(true);
  auto result = result_future.Take();
  EXPECT_FALSE(result.has_value());
  EXPECT_EQ(std::move(result).error().code(),
            HlsDemuxerStatus::Codes::kNetworkReadStopped);
}

TEST_F(HlsNetworkAccessImplUnittest,
       TestSegmentReadInitFailureWaitsForMediaSegment) {
  auto segment =
      MakeSegment(std::nullopt, std::make_tuple(100, 100), InitMode::kPresent);

  const GURL init_uri("https://foo.com");
  const GURL media_uri("https://example.com/content.mp4");

  base::test::TestFuture<void> init_settled;
  base::test::TestFuture<base::OnceCallback<void(bool)>> media_init_future;

  // Init segment fails immediately.
  EXPECT_CALL(*factory_, Setup(_, init_uri, _, _))
      .WillOnce([&](MockDataSource* mock, const GURL& uri, ...) {
        MockDataSourceFactory::ConfigureAsFailure(mock);
        EXPECT_CALL(*mock, Initialize(_))
            .WillOnce([&](base::OnceCallback<void(bool)> cb) {
              std::move(cb).Run(false);
              task_environment_.GetMainThreadTaskRunner()->PostTaskAndReply(
                  FROM_HERE, base::DoNothing(), init_settled.GetCallback());
            });
      });

  // Media segment stays pending until explicitly answered.
  EXPECT_CALL(*factory_, Setup(_, media_uri, _, _))
      .WillOnce([&](MockDataSource* mock, const GURL& uri, ...) {
        MockDataSourceFactory::ConfigureAsSuccess(mock, uri);
        EXPECT_CALL(*mock, Initialize(_))
            .WillOnce([&](base::OnceCallback<void(bool)> cb) {
              media_init_future.SetValue(std::move(cb));
            });
        EXPECT_CALL(*mock, Read(0, SpanSizeEq(16384), _))
            .WillOnce(base::test::RunOnceCallback<2>(500));
      });

  base::test::TestFuture<HlsDataSourceProvider::ReadResult> result_future;
  network_access_->ReadMediaSegment(*segment, /*read_chunked=*/true,
                                    /*include_init_segment=*/true,
                                    result_future.GetCallback());

  ASSERT_TRUE(init_settled.Wait());
  auto media_init_cb = media_init_future.Take();
  EXPECT_FALSE(result_future.IsReady());

  std::move(media_init_cb).Run(true);
  auto result = result_future.Take();
  EXPECT_FALSE(result.has_value());
  EXPECT_EQ(std::move(result).error().code(),
            HlsDemuxerStatus::Codes::kNetworkReadStopped);
}

TEST_F(HlsNetworkAccessImplUnittest,
       TestSegmentReadMediaFailureWaitsForKeyAndInit) {
  auto segment = MakeSegment(std::nullopt, std::make_tuple(100, 100),
                             InitMode::kPresent, "https://example.com/enc.key");

  const GURL key_uri("https://example.com/enc.key");
  const GURL init_uri("https://foo.com");
  const GURL media_uri("https://example.com/content.mp4");

  base::test::TestFuture<base::OnceCallback<void(bool)>> key_init_future;
  base::test::TestFuture<void> key_settled;
  base::test::TestFuture<base::OnceCallback<void(bool)>> init_init_future;
  base::test::TestFuture<void> media_settled;

  // Key stays pending until explicitly answered.
  EXPECT_CALL(*factory_, Setup(_, key_uri, _, _))
      .WillOnce([&](MockDataSource* mock, const GURL& uri, ...) {
        MockDataSourceFactory::ConfigureAsSuccess(mock, uri);
        EXPECT_CALL(*mock, Initialize(_))
            .WillOnce([&](base::OnceCallback<void(bool)> cb) {
              key_init_future.SetValue(std::move(cb));
            });
        EXPECT_CALL(*mock, Read(0, SpanSizeEq(16384), _))
            .WillOnce(
                [](int64_t, base::span<uint8_t> data, DataSource::ReadCB cb) {
                  std::ranges::fill(data.first<16>(), 'x');
                  std::move(cb).Run(16);
                });
        EXPECT_CALL(*mock, Read(16, SpanSizeEq(16384), _))
            .WillOnce([&](int64_t, base::span<uint8_t>, DataSource::ReadCB cb) {
              std::move(cb).Run(0);
              task_environment_.GetMainThreadTaskRunner()->PostTask(
                  FROM_HERE, key_settled.GetCallback());
            });
      });

  // Init segment stays pending until explicitly answered.
  EXPECT_CALL(*factory_, Setup(_, init_uri, _, _))
      .WillOnce([&](MockDataSource* mock, const GURL& uri, ...) {
        MockDataSourceFactory::ConfigureAsSuccess(mock, uri);
        EXPECT_CALL(*mock, Initialize(_))
            .WillOnce([&](base::OnceCallback<void(bool)> cb) {
              init_init_future.SetValue(std::move(cb));
            });
        EXPECT_CALL(*mock, Read(100, SpanSizeEq(100), _))
            .WillOnce(base::test::RunOnceCallback<2>(100));
      });

  // Media segment fails immediately.
  EXPECT_CALL(*factory_, Setup(_, media_uri, _, _))
      .WillOnce([&](MockDataSource* mock, const GURL& uri, ...) {
        MockDataSourceFactory::ConfigureAsFailure(mock);
        EXPECT_CALL(*mock, Initialize(_))
            .WillOnce([&](base::OnceCallback<void(bool)> cb) {
              std::move(cb).Run(false);
              task_environment_.GetMainThreadTaskRunner()->PostTaskAndReply(
                  FROM_HERE, base::DoNothing(), media_settled.GetCallback());
            });
      });

  base::test::TestFuture<HlsDataSourceProvider::ReadResult> result_future;
  network_access_->ReadMediaSegment(*segment, /*read_chunked=*/false,
                                    /*include_init_segment=*/true,
                                    result_future.GetCallback());

  ASSERT_TRUE(media_settled.Wait());
  auto key_init_cb = key_init_future.Take();
  auto init_init_cb = init_init_future.Take();
  EXPECT_FALSE(result_future.IsReady());

  std::move(key_init_cb).Run(true);
  ASSERT_TRUE(key_settled.Wait());
  EXPECT_FALSE(result_future.IsReady());

  std::move(init_init_cb).Run(true);
  auto result = result_future.Take();
  EXPECT_FALSE(result.has_value());
  EXPECT_EQ(std::move(result).error().code(),
            HlsDemuxerStatus::Codes::kNetworkReadStopped);
}

TEST_F(HlsNetworkAccessImplUnittest, ReadManifestEnforcesMimeTypeAndNosniff) {
  struct TestCase {
    std::string mime_type;
    bool has_nosniff;
    bool expect_allowed;
  };
  const TestCase kCases[] = {
      {"application/vnd.apple.mpegurl", true, true},
      {"application/vnd.apple.mpegurl.audio", true, true},
      {"application/x-mpegurl", true, true},
      {"audio/mpegurl", false, true},
      {"audio/x-mpegurl", true, true},
      {"", false, true},
      {"application/octet-stream", false, true},
      {"text/plain", false, true},
      {"video/mp4", false, false},
      {"video/mp4", true, false},
      {"application/octet-stream", true, false},
      {"text/plain", true, false},
      {"", true, false},
      {"text/html", false, false},
  };

  for (const auto& tc : kCases) {
    const GURL manifest_uri("https://example.com/upload.mp4");
    EXPECT_CALL(*factory_, Setup(_, manifest_uri, _, _))
        .WillOnce([&tc](MockDataSource* mock, const GURL& uri, ...) {
          MockDataSourceFactory::ConfigureAsSuccess(mock, uri);
          ON_CALL(*mock, GetMimeType())
              .WillByDefault(testing::ReturnRef(tc.mime_type));
          ON_CALL(*mock, HasNoSniff()).WillByDefault(Return(tc.has_nosniff));
          if (tc.expect_allowed) {
            EXPECT_CALL(*mock, Read(0, SpanSizeEq(16384), _))
                .WillOnce(base::test::RunOnceCallback<2>(16));
            EXPECT_CALL(*mock, Read(16, SpanSizeEq(16384), _))
                .WillOnce(base::test::RunOnceCallback<2>(0));
          } else {
            EXPECT_CALL(*mock, Read(_, _, _)).Times(0);
          }
        });

    base::test::TestFuture<HlsDataSourceProvider::ReadResult> future;
    network_access_->ReadManifest(
        manifest_uri, future.GetCallback(),
        DataSource::FrameOriginPolicy::kBlockCrossOriginRedirects);
    auto result = future.Take();
    EXPECT_EQ(result.has_value(), tc.expect_allowed)
        << "mime_type=" << tc.mime_type << ", nosniff=" << tc.has_nosniff;
    if (!tc.expect_allowed) {
      EXPECT_EQ(std::move(result).error().code(),
                HlsDemuxerStatus::Codes::kInvalidManifest);
    }
  }
}

TEST_F(HlsNetworkAccessImplUnittest,
       ReadManifestAllowsBlockedMimeWhenKillswitchDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kHlsEnforceManifestMimeAndNosniff);

  const GURL manifest_uri("https://example.com/upload.mp4");
  const std::string mime_type = "video/mp4";
  EXPECT_CALL(*factory_, Setup(_, manifest_uri, _, _))
      .WillOnce([&mime_type](MockDataSource* mock, const GURL& uri, ...) {
        MockDataSourceFactory::ConfigureAsSuccess(mock, uri);
        ON_CALL(*mock, GetMimeType())
            .WillByDefault(testing::ReturnRef(mime_type));
        ON_CALL(*mock, HasNoSniff()).WillByDefault(Return(true));
        EXPECT_CALL(*mock, Read(0, SpanSizeEq(16384), _))
            .WillOnce(base::test::RunOnceCallback<2>(16));
        EXPECT_CALL(*mock, Read(16, SpanSizeEq(16384), _))
            .WillOnce(base::test::RunOnceCallback<2>(0));
      });

  base::test::TestFuture<HlsDataSourceProvider::ReadResult> future;
  network_access_->ReadManifest(
      manifest_uri, future.GetCallback(),
      DataSource::FrameOriginPolicy::kBlockCrossOriginRedirects);
  EXPECT_TRUE(future.Take().has_value());
}

TEST_F(HlsNetworkAccessImplUnittest, ReadManifestRejectsTaintedOrigin) {
  const GURL manifest_uri("https://cross-origin.example/manifest.m3u8");
  EXPECT_CALL(*factory_, Setup(_, manifest_uri, _, _))
      .WillOnce([](MockDataSource* mock, const GURL& uri, ...) {
        MockDataSourceFactory::ConfigureAsSuccess(mock, uri);
        ON_CALL(*mock, WouldTaintOrigin()).WillByDefault(Return(true));
        EXPECT_CALL(*mock, Read(_, _, _)).Times(0);
      });

  base::test::TestFuture<HlsDataSourceProvider::ReadResult> future;
  network_access_->ReadManifest(
      manifest_uri, future.GetCallback(),
      DataSource::FrameOriginPolicy::kBlockCrossOriginRedirects);
  auto result = future.Take();
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(std::move(result).error().code(),
            HlsDemuxerStatus::Codes::kNetworkReadStopped);
  EXPECT_EQ(factory_->GetRequestedCorsMode(manifest_uri),
            DataSource::CorsMode::kRequireCors);
}

TEST_F(HlsNetworkAccessImplUnittest,
       ReadManifestAllowsTaintedOriginWhenKillswitchDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kHlsRestrictCrossOriginManifests);

  const GURL manifest_uri("https://cross-origin.example/manifest.m3u8");
  EXPECT_CALL(*factory_, Setup(_, manifest_uri, _, _))
      .WillOnce([](MockDataSource* mock, const GURL& uri, ...) {
        MockDataSourceFactory::ConfigureAsSuccess(mock, uri);
        ON_CALL(*mock, WouldTaintOrigin()).WillByDefault(Return(true));
        EXPECT_CALL(*mock, Read(0, SpanSizeEq(16384), _))
            .WillOnce(base::test::RunOnceCallback<2>(16));
        EXPECT_CALL(*mock, Read(16, SpanSizeEq(16384), _))
            .WillOnce(base::test::RunOnceCallback<2>(0));
      });

  base::test::TestFuture<HlsDataSourceProvider::ReadResult> future;
  network_access_->ReadManifest(
      manifest_uri, future.GetCallback(),
      DataSource::FrameOriginPolicy::kBlockCrossOriginRedirects);
  EXPECT_TRUE(future.Take().has_value());
  EXPECT_EQ(factory_->GetRequestedCorsMode(manifest_uri),
            DataSource::CorsMode::kDefault);
}

TEST_F(HlsNetworkAccessImplUnittest, ReadMediaSegmentUsesDefaultCorsMode) {
  auto segment = MakeSegment(std::nullopt, std::nullopt, InitMode::kPresent,
                             "https://example.com/enc.key");

  const GURL key_uri("https://example.com/enc.key");
  const GURL init_uri("https://foo.com");
  const GURL media_uri("https://example.com/content.mp4");

  EXPECT_CALL(*factory_, Setup(_, key_uri, _, _))
      .WillOnce([](MockDataSource* mock, const GURL& uri, ...) {
        MockDataSourceFactory::ConfigureAsSuccess(mock, uri);
        EXPECT_CALL(*mock, Read(0, SpanSizeEq(16384), _))
            .WillOnce(
                [](int64_t, base::span<uint8_t> data, DataSource::ReadCB cb) {
                  std::ranges::fill(data.first<16>(), 'x');
                  std::move(cb).Run(16);
                });
        EXPECT_CALL(*mock, Read(16, SpanSizeEq(16384), _))
            .WillOnce(base::test::RunOnceCallback<2>(0));
      });
  EXPECT_CALL(*factory_, Setup(_, init_uri, _, _))
      .WillOnce([](MockDataSource* mock, const GURL& uri, ...) {
        MockDataSourceFactory::ConfigureAsSuccess(mock, uri);
        EXPECT_CALL(*mock, Read(0, SpanSizeEq(16384), _))
            .WillOnce(base::test::RunOnceCallback<2>(16));
        EXPECT_CALL(*mock, Read(16, SpanSizeEq(16384), _))
            .WillOnce(base::test::RunOnceCallback<2>(0));
      });
  EXPECT_CALL(*factory_, Setup(_, media_uri, _, _))
      .WillOnce([](MockDataSource* mock, const GURL& uri, ...) {
        MockDataSourceFactory::ConfigureAsSuccess(mock, uri);
        EXPECT_CALL(*mock, Read(0, SpanSizeEq(16384), _))
            .WillOnce(base::test::RunOnceCallback<2>(16));
        EXPECT_CALL(*mock, Read(16, SpanSizeEq(16384), _))
            .WillOnce(base::test::RunOnceCallback<2>(0));
      });

  base::test::TestFuture<HlsDataSourceProvider::ReadResult> future;
  network_access_->ReadMediaSegment(*segment, /*read_chunked=*/false,
                                    /*include_init_segment=*/true,
                                    future.GetCallback());
  ASSERT_TRUE(future.Take().has_value());
  EXPECT_EQ(factory_->GetRequestedCorsMode(key_uri),
            DataSource::CorsMode::kDefault);
  EXPECT_EQ(factory_->GetRequestedCorsMode(init_uri),
            DataSource::CorsMode::kDefault);
  EXPECT_EQ(factory_->GetRequestedCorsMode(media_uri),
            DataSource::CorsMode::kDefault);
  EXPECT_EQ(factory_->GetRequestedFrameOriginPolicy(key_uri),
            DataSource::FrameOriginPolicy::kAllow);
  EXPECT_EQ(factory_->GetRequestedFrameOriginPolicy(init_uri),
            DataSource::FrameOriginPolicy::kAllow);
  EXPECT_EQ(factory_->GetRequestedFrameOriginPolicy(media_uri),
            DataSource::FrameOriginPolicy::kAllow);
}

TEST_F(HlsNetworkAccessImplUnittest,
       CrossOriginManifestBlocksFrameOriginMediaSegmentPreRequest) {
  const auto manifest_origin =
      url::Origin::Create(GURL("https://cdn.example/manifest.m3u8"));

  // Both direct HTTPS and same-host HTTP (mixed-content autoupgrade target)
  // frame-origin media URIs are rejected before any DataSource is created.
  for (const char* media_url :
       {"https://example.com/secret.ts", "http://example.com/secret.ts"}) {
    auto segment = base::MakeRefCounted<hls::MediaSegment>(
        base::Seconds(1), 0, 0, GURL(media_url), manifest_origin, nullptr,
        nullptr, std::nullopt, std::nullopt, false, false, false, false,
        std::nullopt);
    EXPECT_CALL(*factory_, Setup(_, _, _, _)).Times(0);

    base::test::TestFuture<HlsDataSourceProvider::ReadResult> future;
    network_access_->ReadMediaSegment(*segment, /*read_chunked=*/false,
                                      /*include_init_segment=*/true,
                                      future.GetCallback());
    auto result = future.Take();
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(std::move(result).error().code(),
              HlsDemuxerStatus::Codes::kNetworkReadStopped);
  }
}

TEST_F(HlsNetworkAccessImplUnittest,
       CrossOriginManifestBlocksFrameOriginInitAndKeyPreRequest) {
  const auto manifest_origin =
      url::Origin::Create(GURL("https://cdn.example/manifest.m3u8"));

  // Frame-origin init segment is rejected before any fetch starts.
  {
    auto init = base::MakeRefCounted<hls::MediaSegment::InitializationSegment>(
        GURL("https://example.com/init.mp4"), std::nullopt);
    auto segment = base::MakeRefCounted<hls::MediaSegment>(
        base::Seconds(1), 0, 0, GURL("https://cdn.example/seg.ts"),
        manifest_origin, std::move(init), nullptr, std::nullopt, std::nullopt,
        false, false, true, false, std::nullopt);
    EXPECT_CALL(*factory_, Setup(_, _, _, _)).Times(0);

    base::test::TestFuture<HlsDataSourceProvider::ReadResult> future;
    network_access_->ReadMediaSegment(*segment, /*read_chunked=*/false,
                                      /*include_init_segment=*/true,
                                      future.GetCallback());
    auto result = future.Take();
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(std::move(result).error().code(),
              HlsDemuxerStatus::Codes::kNetworkReadStopped);
  }

  // Frame-origin encryption key is rejected before any fetch starts and leaves
  // `enc_data` unpopulated.
  {
    auto enc_data = base::MakeRefCounted<hls::MediaSegment::EncryptionData>(
        GURL("https://example.com/enc.key"), hls::XKeyTagMethod::kAES128,
        hls::XKeyTagKeyFormat::kIdentity, std::make_tuple(0, 0));
    auto segment = base::MakeRefCounted<hls::MediaSegment>(
        base::Seconds(1), 0, 0, GURL("https://cdn.example/seg.ts"),
        manifest_origin, nullptr, enc_data, std::nullopt, std::nullopt, false,
        false, false, false, std::nullopt);
    EXPECT_CALL(*factory_, Setup(_, _, _, _)).Times(0);

    base::test::TestFuture<HlsDataSourceProvider::ReadResult> future;
    network_access_->ReadMediaSegment(*segment, /*read_chunked=*/false,
                                      /*include_init_segment=*/true,
                                      future.GetCallback());
    auto result = future.Take();
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(std::move(result).error().code(),
              HlsDemuxerStatus::Codes::kNetworkReadStopped);
    EXPECT_TRUE(enc_data->NeedsKeyFetch());
  }
}

TEST_F(HlsNetworkAccessImplUnittest,
       CrossOriginManifestPassesBlockPolicyAndAllowsOwnAndCorsThirdParty) {
  const auto manifest_origin =
      url::Origin::Create(GURL("https://cdn.example/manifest.m3u8"));
  const GURL key_uri("https://other-cdn.example/enc.key");
  const GURL init_uri("https://cdn.example/init.mp4");
  const GURL media_uri("https://other-cdn.example/seg.ts");

  auto init = base::MakeRefCounted<hls::MediaSegment::InitializationSegment>(
      init_uri, std::nullopt);
  auto enc_data = base::MakeRefCounted<hls::MediaSegment::EncryptionData>(
      key_uri, hls::XKeyTagMethod::kAES128, hls::XKeyTagKeyFormat::kIdentity,
      std::make_tuple(0, 0));
  auto segment = base::MakeRefCounted<hls::MediaSegment>(
      base::Seconds(1), 0, 0, media_uri, manifest_origin, std::move(init),
      enc_data, std::nullopt, std::nullopt, false, false, true, false,
      std::nullopt);

  EXPECT_CALL(*factory_, Setup(_, key_uri, _, _))
      .WillOnce([](MockDataSource* mock, const GURL& uri, ...) {
        MockDataSourceFactory::ConfigureAsSuccess(mock, uri);
        EXPECT_CALL(*mock, Read(0, SpanSizeEq(16384), _))
            .WillOnce(
                [](int64_t, base::span<uint8_t> data, DataSource::ReadCB cb) {
                  std::ranges::fill(data.first<16>(), 'k');
                  std::move(cb).Run(16);
                });
        EXPECT_CALL(*mock, Read(16, SpanSizeEq(16384), _))
            .WillOnce(base::test::RunOnceCallback<2>(0));
      });
  EXPECT_CALL(*factory_, Setup(_, init_uri, _, _))
      .WillOnce([](MockDataSource* mock, const GURL& uri, ...) {
        MockDataSourceFactory::ConfigureAsSuccess(mock, uri);
        EXPECT_CALL(*mock, Read(0, SpanSizeEq(16384), _))
            .WillOnce(base::test::RunOnceCallback<2>(16));
        EXPECT_CALL(*mock, Read(16, SpanSizeEq(16384), _))
            .WillOnce(base::test::RunOnceCallback<2>(0));
      });
  EXPECT_CALL(*factory_, Setup(_, media_uri, _, _))
      .WillOnce([](MockDataSource* mock, const GURL& uri, ...) {
        MockDataSourceFactory::ConfigureAsSuccess(mock, uri);
        EXPECT_CALL(*mock, Read(0, SpanSizeEq(16384), _))
            .WillOnce(base::test::RunOnceCallback<2>(16));
        EXPECT_CALL(*mock, Read(16, SpanSizeEq(16384), _))
            .WillOnce(base::test::RunOnceCallback<2>(0));
      });

  base::test::TestFuture<HlsDataSourceProvider::ReadResult> future;
  network_access_->ReadMediaSegment(*segment, /*read_chunked=*/false,
                                    /*include_init_segment=*/true,
                                    future.GetCallback());
  ASSERT_TRUE(future.Take().has_value());
  EXPECT_EQ(factory_->GetRequestedFrameOriginPolicy(key_uri),
            DataSource::FrameOriginPolicy::kBlock);
  EXPECT_EQ(factory_->GetRequestedFrameOriginPolicy(init_uri),
            DataSource::FrameOriginPolicy::kBlock);
  EXPECT_EQ(factory_->GetRequestedFrameOriginPolicy(media_uri),
            DataSource::FrameOriginPolicy::kBlock);
}

TEST_F(HlsNetworkAccessImplUnittest,
       CrossOriginManifestDefenseInDepthRejectsFrameOriginRedirectResponse) {
  const auto manifest_origin =
      url::Origin::Create(GURL("https://cdn.example/manifest.m3u8"));
  const GURL media_uri("https://cdn.example/redirect.ts");
  const GURL frame_secret("https://example.com/secret.ts");

  auto segment = base::MakeRefCounted<hls::MediaSegment>(
      base::Seconds(1), 0, 0, media_uri, manifest_origin, nullptr, nullptr,
      std::nullopt, std::nullopt, false, false, false, false, std::nullopt);

  // Even if a non-MultiBuffer data source follows a cross-origin redirect to
  // the frame's origin (reporting `WouldTaintOrigin() == false`),
  // `MediaSegmentSecurityChecks` still rejects it.
  EXPECT_CALL(*factory_, Setup(_, media_uri, _, _))
      .WillOnce([frame_secret](MockDataSource* mock, const GURL&, ...) {
        MockDataSourceFactory::ConfigureAsRedirect(mock, frame_secret);
        EXPECT_CALL(*mock, Read(0, SpanSizeEq(16384), _))
            .WillOnce(base::test::RunOnceCallback<2>(16));
        EXPECT_CALL(*mock, Read(16, SpanSizeEq(16384), _))
            .WillOnce(base::test::RunOnceCallback<2>(0));
      });

  base::test::TestFuture<HlsDataSourceProvider::ReadResult> future;
  network_access_->ReadMediaSegment(*segment, /*read_chunked=*/false,
                                    /*include_init_segment=*/true,
                                    future.GetCallback());
  auto result = future.Take();
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(std::move(result).error().code(),
            HlsDemuxerStatus::Codes::kNetworkReadStopped);
  EXPECT_EQ(factory_->GetRequestedFrameOriginPolicy(media_uri),
            DataSource::FrameOriginPolicy::kBlock);
}

TEST_F(HlsNetworkAccessImplUnittest, ReadManifestFrameOriginPolicyEnforcement) {
  // 1. Default root manifest passes `kBlockCrossOriginRedirects`, and
  // defense-in-depth rejects a cross-origin redirect to the frame's origin.
  {
    const GURL cdn_manifest("https://cdn.example/root.m3u8");
    const GURL frame_secret("https://example.com/secret.m3u8");
    EXPECT_CALL(*factory_, Setup(_, cdn_manifest, _, _))
        .WillOnce([frame_secret](MockDataSource* mock, const GURL&, ...) {
          MockDataSourceFactory::ConfigureAsRedirect(mock, frame_secret);
          EXPECT_CALL(*mock, Read(0, SpanSizeEq(16384), _))
              .WillOnce(base::test::RunOnceCallback<2>(16));
          EXPECT_CALL(*mock, Read(16, SpanSizeEq(16384), _))
              .WillOnce(base::test::RunOnceCallback<2>(0));
        });

    base::test::TestFuture<HlsDataSourceProvider::ReadResult> future;
    network_access_->ReadManifest(
        cdn_manifest, future.GetCallback(),
        DataSource::FrameOriginPolicy::kBlockCrossOriginRedirects);
    auto result = future.Take();
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(std::move(result).error().code(),
              HlsDemuxerStatus::Codes::kNetworkReadStopped);
    EXPECT_EQ(factory_->GetRequestedFrameOriginPolicy(cdn_manifest),
              DataSource::FrameOriginPolicy::kBlockCrossOriginRedirects);
  }

  // 2. Child manifest with `kBlock` rejects direct frame-origin (and HTTP
  // upgrade) URIs before any DataSource is created.
  for (const char* frame_url :
       {"https://example.com/child.m3u8", "http://example.com/child.m3u8"}) {
    EXPECT_CALL(*factory_, Setup(_, _, _, _)).Times(0);
    base::test::TestFuture<HlsDataSourceProvider::ReadResult> future;
    network_access_->ReadManifest(GURL(frame_url), future.GetCallback(),
                                  DataSource::FrameOriginPolicy::kBlock);
    auto result = future.Take();
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(std::move(result).error().code(),
              HlsDemuxerStatus::Codes::kNetworkReadStopped);
  }

  // 3. Child manifest with `kBlock` passes `kBlock` to the factory and allows
  // cross-origin child playlists.
  {
    const GURL child_manifest("https://cdn.example/child.m3u8");
    EXPECT_CALL(*factory_, Setup(_, child_manifest, _, _))
        .WillOnce([](MockDataSource* mock, const GURL& uri, ...) {
          MockDataSourceFactory::ConfigureAsSuccess(mock, uri);
          EXPECT_CALL(*mock, Read(0, SpanSizeEq(16384), _))
              .WillOnce(base::test::RunOnceCallback<2>(16));
          EXPECT_CALL(*mock, Read(16, SpanSizeEq(16384), _))
              .WillOnce(base::test::RunOnceCallback<2>(0));
        });

    base::test::TestFuture<HlsDataSourceProvider::ReadResult> future;
    network_access_->ReadManifest(child_manifest, future.GetCallback(),
                                  DataSource::FrameOriginPolicy::kBlock);
    ASSERT_TRUE(future.Take().has_value());
    EXPECT_EQ(factory_->GetRequestedFrameOriginPolicy(child_manifest),
              DataSource::FrameOriginPolicy::kBlock);
  }
}

TEST_F(HlsNetworkAccessImplUnittest,
       ReadManifestAllowsNonRedirectedSyntheticRootManifestOnFrameOrigin) {
  const GURL cdn_manifest("https://cdn.example/root.m3u8");
  const GURL frame_origin_url("https://example.com/");

  // A non-redirected synthetic `new Response()` returned by the frame's own
  // service worker for a cross-origin root manifest URL resolves
  // `GetUrlDataOrigin()` to the frame origin while `DidRedirect()` is false.
  // `kBlockCrossOriginRedirects` must allow it.
  {
    EXPECT_CALL(*factory_, Setup(_, cdn_manifest, _, _))
        .WillOnce(
            [frame_origin_url](MockDataSource* mock, const GURL& uri, ...) {
              MockDataSourceFactory::ConfigureAsSuccess(mock, uri);
              ON_CALL(*mock, GetUrlDataOrigin())
                  .WillByDefault(Return(frame_origin_url));
              EXPECT_CALL(*mock, Read(0, SpanSizeEq(16384), _))
                  .WillOnce(base::test::RunOnceCallback<2>(16));
              EXPECT_CALL(*mock, Read(16, SpanSizeEq(16384), _))
                  .WillOnce(base::test::RunOnceCallback<2>(0));
            });

    base::test::TestFuture<HlsDataSourceProvider::ReadResult> future;
    network_access_->ReadManifest(
        cdn_manifest, future.GetCallback(),
        DataSource::FrameOriginPolicy::kBlockCrossOriginRedirects);
    auto result = future.Take();
    ASSERT_TRUE(result.has_value());
    EXPECT_FALSE(result.value()->SecurityInfo().did_redirect);
    EXPECT_TRUE(result.value()->SecurityInfo().response_origins.contains(
        url::Origin::Create(frame_origin_url)));
    EXPECT_EQ(factory_->GetRequestedFrameOriginPolicy(cdn_manifest),
              DataSource::FrameOriginPolicy::kBlockCrossOriginRedirects);
  }

  // Under `kBlock` (subresource of a cross-origin manifest), a non-redirected
  // response resolving to the frame origin is still rejected.
  {
    const GURL cdn_child("https://cdn.example/child.m3u8");
    EXPECT_CALL(*factory_, Setup(_, cdn_child, _, _))
        .WillOnce(
            [frame_origin_url](MockDataSource* mock, const GURL& uri, ...) {
              MockDataSourceFactory::ConfigureAsSuccess(mock, uri);
              ON_CALL(*mock, GetUrlDataOrigin())
                  .WillByDefault(Return(frame_origin_url));
              EXPECT_CALL(*mock, Read(0, SpanSizeEq(16384), _))
                  .WillOnce(base::test::RunOnceCallback<2>(16));
              EXPECT_CALL(*mock, Read(16, SpanSizeEq(16384), _))
                  .WillOnce(base::test::RunOnceCallback<2>(0));
            });

    base::test::TestFuture<HlsDataSourceProvider::ReadResult> future;
    network_access_->ReadManifest(cdn_child, future.GetCallback(),
                                  DataSource::FrameOriginPolicy::kBlock);
    auto result = future.Take();
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(std::move(result).error().code(),
              HlsDemuxerStatus::Codes::kNetworkReadStopped);
  }
}

TEST_F(HlsNetworkAccessImplUnittest,
       CrossOriginManifestAllowsFrameOriginWhenKillswitchDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kHlsBlockCrossOriginManifestFrameAccess);

  const auto manifest_origin =
      url::Origin::Create(GURL("https://cdn.example/manifest.m3u8"));
  const GURL frame_media("https://example.com/video.ts");
  auto segment = base::MakeRefCounted<hls::MediaSegment>(
      base::Seconds(1), 0, 0, frame_media, manifest_origin, nullptr, nullptr,
      std::nullopt, std::nullopt, false, false, false, false, std::nullopt);

  EXPECT_CALL(*factory_, Setup(_, frame_media, _, _))
      .WillOnce([](MockDataSource* mock, const GURL& uri, ...) {
        MockDataSourceFactory::ConfigureAsSuccess(mock, uri);
        EXPECT_CALL(*mock, Read(0, SpanSizeEq(16384), _))
            .WillOnce(base::test::RunOnceCallback<2>(16));
        EXPECT_CALL(*mock, Read(16, SpanSizeEq(16384), _))
            .WillOnce(base::test::RunOnceCallback<2>(0));
      });

  base::test::TestFuture<HlsDataSourceProvider::ReadResult> future;
  network_access_->ReadMediaSegment(*segment, /*read_chunked=*/false,
                                    /*include_init_segment=*/true,
                                    future.GetCallback());
  ASSERT_TRUE(future.Take().has_value());
  EXPECT_EQ(factory_->GetRequestedFrameOriginPolicy(frame_media),
            DataSource::FrameOriginPolicy::kAllow);
}

TEST_F(HlsNetworkAccessImplUnittest,
       ReadManifestInvokesCallbackWithAbortedOnDestruction) {
  const GURL manifest_uri("https://example.com/manifest.m3u8");
  base::test::TestFuture<DataSource::ReadCB> read_cb_future;

  EXPECT_CALL(*factory_, Setup(_, manifest_uri, _, _))
      .WillOnce([&](MockDataSource* mock, const GURL& uri, ...) {
        MockDataSourceFactory::ConfigureAsSuccess(mock, uri);
        EXPECT_CALL(*mock, Read(0, SpanSizeEq(16384), _))
            .WillOnce([&](int64_t, base::span<uint8_t>, DataSource::ReadCB cb) {
              read_cb_future.SetValue(std::move(cb));
            });
      });

  base::test::TestFuture<HlsDataSourceProvider::ReadResult> result_future;
  network_access_->ReadManifest(
      manifest_uri, result_future.GetCallback(),
      DataSource::FrameOriginPolicy::kBlockCrossOriginRedirects);

  auto read_cb = read_cb_future.Take();
  std::move(read_cb).Run(16);

  // Destroy `network_access_` before `ReadUntilExhaustedHelper` runs on the
  // task queue. The caller's callback must still receive `kNetworkReadAborted`
  // rather than being dropped.
  factory_ = nullptr;
  network_access_.reset();

  auto result = result_future.Take();
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(std::move(result).error().code(),
            HlsDemuxerStatus::Codes::kNetworkReadAborted);
}

}  // namespace media
