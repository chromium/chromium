// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/filters/hls_data_source_provider_impl.h"

#include <memory>
#include <string>
#include <vector>

#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/simple_test_tick_clock.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "media/base/mock_media_log.h"
#include "media/filters/hls_test_helpers.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/url_util.h"

namespace media {

using base::test::RunOnceCallback;
using testing::_;
using testing::AtLeast;
using testing::ByMove;
using testing::DoAll;
using testing::Eq;
using testing::Invoke;
using testing::NiceMock;
using testing::NotNull;
using testing::Ref;
using testing::Return;
using testing::SaveArg;
using testing::SetArgPointee;
using testing::StrictMock;

class HlsDataSourceProviderImplUnittest : public testing::Test {
 public:
  ~HlsDataSourceProviderImplUnittest() override = default;
  HlsDataSourceProviderImplUnittest() { RecreateImpl(); }

  void RecreateImpl() {
    auto factory = std::make_unique<MockDataSourceFactory>();
    factory_ = factory.get();
    impl_ = std::make_unique<HlsDataSourceProviderImpl>(std::move(factory));
  }

 protected:
  base::test::TaskEnvironment task_environment_;
  std::unique_ptr<HlsDataSourceProviderImpl> impl_;

  raw_ptr<MockDataSourceFactory> factory_;
};

TEST_F(HlsDataSourceProviderImplUnittest, TestReadFromUrlOnce) {
  // The entire read is satisfied, so there is more to read.
  factory_->AddReadExpectation(0, 16384, 16384);
  {
    base::test::TestFuture<HlsDataSourceProvider::ReadResult> future;
    impl_->ReadFromUrl({GURL("https://example.com"), std::nullopt},
                       future.GetCallback());
    auto result = future.Take();
    ASSERT_TRUE(result.has_value());
    auto stream = std::move(result).value();
    ASSERT_EQ(stream->read_position(), 16384lu);
    ASSERT_EQ(stream->buffer_size(), 16384lu);
    ASSERT_EQ(stream->max_read_position(), std::nullopt);
    ASSERT_TRUE(stream->CanReadMore());
  }

  // Only got 400 bytes of requested, so the stream is _probably_ ended, but
  // we'd have to read again (and get a 0) to be sure.
  factory_->AddReadExpectation(0, 16384, 400);
  {
    base::test::TestFuture<HlsDataSourceProvider::ReadResult> future;
    impl_->ReadFromUrl({GURL("https://example.com"), std::nullopt},
                       future.GetCallback());
    auto result = future.Take();
    ASSERT_TRUE(result.has_value());
    auto stream = std::move(result).value();
    ASSERT_TRUE(stream->CanReadMore());
    ASSERT_EQ(stream->read_position(), 400lu);
    ASSERT_EQ(stream->buffer_size(), 16384lu);
    ASSERT_EQ(stream->max_read_position(), std::nullopt);
  }

  // The data source should only be limited to 4242 total bytes and should start
  // at an offset of 99. The read should be from 99, size of 4242.
  factory_->AddReadExpectation(99, 4242, 4242);
  {
    base::test::TestFuture<HlsDataSourceProvider::ReadResult> future;
    impl_->ReadFromUrl({GURL("https://example.com"),
                        hls::types::ByteRange::Validate(4242, 99)},
                       future.GetCallback());
    auto result = future.Take();
    ASSERT_TRUE(result.has_value());
    auto stream = std::move(result).value();
    ASSERT_EQ(stream->read_position(), 4341lu);
    ASSERT_EQ(stream->buffer_size(), 4242lu);
    ASSERT_EQ(stream->max_read_position().value_or(0), 4341lu);
    ASSERT_FALSE(stream->CanReadMore());
  }
}

TEST_F(HlsDataSourceProviderImplUnittest, TestReadFromUrlThenReadAgain) {
  factory_->AddReadExpectation(0, 16384, 16384);
  factory_->AddReadExpectation(16384, 16384, 16384);
  factory_->AddReadExpectation(32768, 16384, 3);
  factory_->AddReadExpectation(32771, 16384, 0);

  base::test::TestFuture<HlsDataSourceProvider::ReadResult> read1;
  impl_->ReadFromUrl({GURL("https://example.com"), std::nullopt},
                     read1.GetCallback());
  auto result1 = read1.Take();
  ASSERT_TRUE(result1.has_value());
  auto stream = std::move(result1).value();
  ASSERT_EQ(stream->read_position(), 16384lu);
  ASSERT_EQ(stream->buffer_size(), 16384lu);
  ASSERT_TRUE(stream->CanReadMore());

  base::test::TestFuture<HlsDataSourceProvider::ReadResult> read2;
  impl_->ReadFromExistingStream(std::move(stream), read2.GetCallback());
  auto result2 = read2.Take();
  ASSERT_TRUE(result2.has_value());
  stream = std::move(result2).value();
  ASSERT_EQ(stream->read_position(), 32768lu);
  ASSERT_EQ(stream->buffer_size(), 32768lu);
  ASSERT_TRUE(stream->CanReadMore());

  base::test::TestFuture<HlsDataSourceProvider::ReadResult> read3;
  impl_->ReadFromExistingStream(std::move(stream), read3.GetCallback());
  auto result3 = read3.Take();
  ASSERT_TRUE(result3.has_value());
  stream = std::move(result3).value();
  ASSERT_EQ(stream->read_position(), 32771lu);
  ASSERT_EQ(stream->buffer_size(), 49152lu);
  ASSERT_TRUE(stream->CanReadMore());

  base::test::TestFuture<HlsDataSourceProvider::ReadResult> read4;
  impl_->ReadFromExistingStream(std::move(stream), read4.GetCallback());
  auto result4 = read4.Take();
  ASSERT_TRUE(result4.has_value());
  stream = std::move(result4).value();
  ASSERT_EQ(stream->read_position(), 32771lu);
  ASSERT_EQ(stream->buffer_size(), 32771lu);
  ASSERT_FALSE(stream->CanReadMore());
}

TEST_F(HlsDataSourceProviderImplUnittest, TestAbortMidDownload) {
  DataSource::ReadCB read_cb;
  MockDataSource* mock_ds;
  MockDataSource** write_out = &mock_ds;
  base::RunLoop read_started;
  EXPECT_CALL(*factory_, Setup(_, GURL("https://example.com"), _, _))
      .WillOnce([&read_cb, &write_out, &read_started](auto* data_source,
                                                      const auto&, ...) {
        EXPECT_CALL(*data_source, Initialize)
            .WillOnce(RunOnceCallback<0>(true));
        EXPECT_CALL(*data_source, GetUrlDataOrigin())
            .WillOnce(testing::Return(GURL("https://example.com")));
        EXPECT_CALL(*data_source, Stop()).Times(0);
        EXPECT_CALL(*data_source, Abort()).Times(0);
        EXPECT_CALL(*data_source, Read(0, _, _))
            .WillOnce([&read_cb, &read_started](auto, auto, auto cb) {
              read_cb = std::move(cb);
              read_started.Quit();
            });
        *write_out = data_source;
      });

  // The Read CB is captured, and so will not execute right away.
  base::test::TestFuture<HlsDataSourceProvider::ReadResult> read_future;
  impl_->ReadFromUrl({GURL("https://example.com"), std::nullopt},
                     read_future.GetCallback());

  // Wait until the read starts and verify it is blocked.
  read_started.Run();
  ASSERT_FALSE(read_future.IsReady());
  ASSERT_TRUE(!!read_cb);

  // Deleting the HlsDataSourceproviderImpl will stop all existing reads.
  EXPECT_CALL(*mock_ds, Stop());
  RecreateImpl();

  // Run with aborted signal.
  std::move(read_cb).Run(-2);
  EXPECT_TRUE(read_future.Wait());
}

TEST_F(HlsDataSourceProviderImplUnittest, AbortMidInit) {
  base::RunLoop init_started;
  EXPECT_CALL(*factory_, Setup(_, GURL("https://example.com"), _, _))
      .WillOnce([&init_started](MockDataSource* mock, const GURL&, ...) {
        // Don't run init cb!
        EXPECT_CALL(*mock, Initialize).WillOnce([&init_started](auto) {
          init_started.Quit();
        });
        EXPECT_CALL(*mock, Stop());
      });

  base::test::TestFuture<HlsDataSourceProvider::ReadResult> read_future;
  impl_->ReadFromUrl({GURL("https://example.com"), std::nullopt},
                     read_future.GetCallback());

  // Despite the init never returning, it is stored in the `data_source_map_`
  // and all entries there get stopped on teardown.
  init_started.Run();

  // Should be false, because the stream init function won't post its callback.
  ASSERT_FALSE(read_future.IsReady());
}

TEST_F(HlsDataSourceProviderImplUnittest, ReadSegmentWithRedirect) {
  HlsDataSourceProvider::UrlDataSegment segment(GURL("http://evil.com"),
                                                std::nullopt);

  {
    MockDataSourceFactory::DataSourceBehavior params;
    params.would_taint_origin = true;
    params.original_uri = GURL("http://evil.com");
    params.redirect_uri = "http://innocent.com";
    params.read_expectations = {
        // Request 16k, but only 4k is read. Another read then happens and the
        // 0 byte EOS read happens.
        std::make_tuple(0, 16384, 4096),
        std::make_tuple(4096, 16384, 0),
    };
    factory_->Expect(std::move(params));
  }

  base::test::TestFuture<HlsDataSourceProvider::ReadResult> first_future;
  impl_->ReadFromUrl(std::move(segment), first_future.GetCallback());
  auto first_result = first_future.Take();
  ASSERT_TRUE(first_result.has_value());
  auto first_read = std::move(first_result).value();
  ASSERT_NE(first_read, nullptr);
  ASSERT_TRUE(first_read->CanReadMore());
  ASSERT_FALSE(first_read->RequiresInit());

  base::test::TestFuture<HlsDataSourceProvider::ReadResult> second_future;
  impl_->ReadFromExistingStream(std::move(first_read),
                                second_future.GetCallback());
  auto second_result = second_future.Take();
  ASSERT_TRUE(second_result.has_value());
  auto second_read = std::move(second_result).value();
  ASSERT_NE(second_read, nullptr);
  ASSERT_FALSE(second_read->CanReadMore());
  ASSERT_FALSE(second_read->RequiresInit());
  ASSERT_EQ(second_read->SecurityInfo().response_origins.size(), 1u);
  ASSERT_EQ(*second_read->SecurityInfo().response_origins.begin(),
            url::Origin::Create(GURL("http://innocent.com")));
}

TEST_F(HlsDataSourceProviderImplUnittest, TestCrossOriginRangeRequest) {
  HlsDataSourceProvider::UrlDataSegment segment(
      GURL("http://example.com"), hls::types::ByteRange::Validate(10, 0));

  const GURL url("http://example.com");
  EXPECT_CALL(*factory_, Setup(_, url, _, _))
      .WillOnce([](MockDataSource* mock, const GURL& uri, ...) {
        MockDataSourceFactory::ConfigureAsSuccess(mock, uri);
        EXPECT_CALL(*mock, WouldTaintOrigin())
            .WillOnce(Return(false))
            .WillOnce(Return(true));
      });

  base::test::TestFuture<HlsDataSourceProvider::ReadResult> future;
  impl_->ReadFromUrl(std::move(segment), future.GetCallback());
  auto result = future.Take();
  ASSERT_FALSE(result.has_value());
  ASSERT_EQ(std::move(result).error(),
            HlsDemuxerStatus::Codes::kNetworkReadError);
}

TEST_F(HlsDataSourceProviderImplUnittest, ReadSegmentWithDifferentDataOrigin) {
  HlsDataSourceProvider::UrlDataSegment segment(GURL("http://evil.com"),
                                                std::nullopt);

  const GURL url("http://evil.com");
  EXPECT_CALL(*factory_, Setup(_, url, _, _))
      .WillOnce([](MockDataSource* mock, const GURL& uri, ...) {
        MockDataSourceFactory::ConfigureAsSuccess(mock, uri);
        ON_CALL(*mock, GetUrlAfterRedirects())
            .WillByDefault(testing::Return(GURL("http://evil.com")));
        ON_CALL(*mock, GetUrlDataOrigin())
            .WillByDefault(testing::Return(GURL("http://innocent.com")));
        EXPECT_CALL(*mock, Read(0, SpanSizeEq(16384), _))
            .WillOnce(base::test::RunOnceCallback<2>(4096));
      });

  base::test::TestFuture<HlsDataSourceProvider::ReadResult> future;
  impl_->ReadFromUrl(std::move(segment), future.GetCallback());
  auto result = future.Take();
  ASSERT_TRUE(result.has_value());
  auto first_read = std::move(result).value();
  ASSERT_NE(first_read, nullptr);
  ASSERT_TRUE(first_read->CanReadMore());
  ASSERT_FALSE(first_read->RequiresInit());
  ASSERT_EQ(first_read->SecurityInfo().response_origins.size(), 1u);
  ASSERT_EQ(*first_read->SecurityInfo().response_origins.begin(),
            url::Origin::Create(GURL("http://innocent.com")));
}

TEST_F(HlsDataSourceProviderImplUnittest, ReadFromDataUrl) {
  EXPECT_CALL(*factory_, Setup).Times(0);

  const GURL data_url("data:text/plain;base64,SGVsbG8sIFdvcmxkIQ==");
  {
    base::test::TestFuture<HlsDataSourceProvider::ReadResult> future;
    impl_->ReadFromUrl({data_url, std::nullopt}, future.GetCallback());
    auto result = future.Take();
    ASSERT_TRUE(result.has_value());
    auto stream = std::move(result).value();
    EXPECT_EQ(stream->AsString(), "Hello, World!");
    EXPECT_EQ(stream->buffer_size(), 13u);
    EXPECT_EQ(stream->read_position(), 13u);
    EXPECT_FALSE(stream->CanReadMore());
    EXPECT_FALSE(stream->RequiresInit());
    EXPECT_EQ(stream->uri(), data_url);
    EXPECT_TRUE(stream->SecurityInfo().response_origins.empty());
  }

  // Ranged read on a data: URL.
  {
    base::test::TestFuture<HlsDataSourceProvider::ReadResult> future;
    impl_->ReadFromUrl({data_url, hls::types::ByteRange::Validate(5, 7)},
                       future.GetCallback());
    auto result = future.Take();
    ASSERT_TRUE(result.has_value());
    auto stream = std::move(result).value();
    EXPECT_EQ(stream->AsString(), "World");
    EXPECT_EQ(stream->buffer_size(), 5u);
    EXPECT_EQ(stream->read_position(), 12u);
    EXPECT_FALSE(stream->CanReadMore());
    EXPECT_FALSE(stream->RequiresInit());
    EXPECT_TRUE(stream->SecurityInfo().has_range_request);
  }

  // Out-of-bounds ranged read on a data: URL should fail with
  // kNetworkReadError.
  {
    base::test::TestFuture<HlsDataSourceProvider::ReadResult> future;
    impl_->ReadFromUrl({data_url, hls::types::ByteRange::Validate(10, 7)},
                       future.GetCallback());
    auto result = future.Take();
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error(), HlsDemuxerStatus::Codes::kNetworkReadError);
  }

  // Empty or invalid data: URL should fail with kNetworkReadError.
  {
    base::test::TestFuture<HlsDataSourceProvider::ReadResult> future;
    impl_->ReadFromUrl({GURL("data:text/plain;base64,"), std::nullopt},
                       future.GetCallback());
    auto result = future.Take();
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error(), HlsDemuxerStatus::Codes::kNetworkReadError);
  }
}

TEST_F(HlsDataSourceProviderImplUnittest, RedirectToDataUrlIsDisallowed) {
  HlsDataSourceProvider::UrlDataSegment segment(GURL("http://example.com"),
                                                std::nullopt);

  {
    MockDataSourceFactory::DataSourceBehavior params;
    params.original_uri = GURL("http://example.com");
    params.redirect_uri = "data:text/plain;base64,SGVsbG8sIFdvcmxkIQ==";
    factory_->Expect(std::move(params));
  }

  base::test::TestFuture<HlsDataSourceProvider::ReadResult> future;
  impl_->ReadFromUrl(std::move(segment), future.GetCallback());
  auto result = future.Take();
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error(), HlsDemuxerStatus::Codes::kNetworkReadError);
}

TEST_F(HlsDataSourceProviderImplUnittest, LocalSchemesAreDisallowed) {
  url::ScopedSchemeRegistryForTests scoped_registry;
  url::AddLocalScheme("content");
  url::AddLocalScheme("externalfile");

  const std::vector<GURL> disallowed_urls = {
      GURL("file:///tmp/manifest.m3u8"),
      GURL("content://org.chromium.chrome.FileProvider/downloads/secret.txt"),
      GURL("externalfile://drive/root/manifest.m3u8"),
      GURL("blob:file:///1234-5678"),
      GURL("filesystem:file:///temporary/manifest.m3u8"),
      GURL("blob:content://org.chromium.chrome.FileProvider/1234-5678"),
  };

  for (const auto& url : disallowed_urls) {
    MockDataSourceFactory::DataSourceBehavior params;
    params.original_uri = url;
    factory_->Expect(std::move(params));

    base::RunLoop run_loop;
    bool has_error = false;
    impl_->ReadFromUrl(
        {url, std::nullopt},
        base::BindOnce(
            [](bool* error_canary, base::OnceClosure quit_closure,
               HlsDataSourceProvider::ReadResult result) {
              ASSERT_FALSE(result.has_value());
              EXPECT_EQ(result.error(),
                        HlsDemuxerStatus::Codes::kInvalidContentScheme);
              *error_canary = true;
              std::move(quit_closure).Run();
            },
            &has_error, run_loop.QuitClosure()));
    run_loop.Run();
    EXPECT_TRUE(has_error) << "Failed for URL: " << url;
    RecreateImpl();
  }
}

TEST_F(HlsDataSourceProviderImplUnittest,
       OpaqueServiceWorkerSubstitutionIsDisallowed) {
  const GURL seg_url("https://victim.com/media/seg2.m4s");
  const GURL private_url("https://victim.com/private.bin");

  EXPECT_CALL(*factory_, Setup(_, seg_url, _, _))
      .WillOnce([private_url](MockDataSource* mock, const GURL& uri, ...) {
        MockDataSourceFactory::ConfigureAsSuccess(mock, uri);
        ON_CALL(*mock, WouldTaintOrigin()).WillByDefault(Return(true));
        ON_CALL(*mock, GetUrlDataOrigin()).WillByDefault(Return(private_url));
        ON_CALL(*mock, HasOpaqueServiceWorkerSubstitution())
            .WillByDefault(Return(true));
        EXPECT_CALL(*mock, Read(_, _, _)).Times(0);
      });

  base::test::TestFuture<HlsDataSourceProvider::ReadResult> future;
  impl_->ReadFromUrl({seg_url, std::nullopt}, future.GetCallback());
  auto result = future.Take();
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error(), HlsDemuxerStatus::Codes::kNetworkReadStopped);
}

TEST_F(HlsDataSourceProviderImplUnittest,
       MidStreamOpaqueServiceWorkerSubstitutionIsDisallowed) {
  const GURL seg_url("https://victim.com/media/seg2.m4s");
  MockDataSource* mock_ds = nullptr;

  EXPECT_CALL(*factory_, Setup(_, seg_url, _, _))
      .WillOnce([&mock_ds](MockDataSource* mock, const GURL& uri, ...) {
        MockDataSourceFactory::ConfigureAsSuccess(mock, uri);
        ON_CALL(*mock, WouldTaintOrigin()).WillByDefault(Return(true));
        EXPECT_CALL(*mock, Read(0, SpanSizeEq(16384), _))
            .WillOnce(base::test::RunOnceCallback<2>(4096));
        mock_ds = mock;
      });

  base::test::TestFuture<HlsDataSourceProvider::ReadResult> first_future;
  impl_->ReadFromUrl({seg_url, std::nullopt}, first_future.GetCallback());
  auto first_result = first_future.Take();
  ASSERT_TRUE(first_result.has_value());
  auto first_read = std::move(first_result).value();
  ASSERT_NE(first_read, nullptr);
  ASSERT_NE(mock_ds, nullptr);

  ON_CALL(*mock_ds, HasOpaqueServiceWorkerSubstitution())
      .WillByDefault(Return(true));
  EXPECT_CALL(*mock_ds, Read(4096, _, _)).Times(0);

  base::test::TestFuture<HlsDataSourceProvider::ReadResult> second_future;
  impl_->ReadFromExistingStream(std::move(first_read),
                                second_future.GetCallback());
  auto second_result = second_future.Take();
  ASSERT_FALSE(second_result.has_value());
  EXPECT_EQ(second_result.error(),
            HlsDemuxerStatus::Codes::kNetworkReadStopped);
}

}  // namespace media
