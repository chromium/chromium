// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/update_client/pipeline.h"

#include <stdint.h>

#include <atomic>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/containers/to_vector.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/test/test_waitable_event.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "base/values.h"
#include "components/crx_file/crx_verifier.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/testing_pref_service.h"
#include "components/update_client/cancellation.h"
#include "components/update_client/crx_cache.h"
#include "components/update_client/crx_downloader.h"
#include "components/update_client/crx_downloader_factory.h"
#include "components/update_client/patcher.h"
#include "components/update_client/persisted_data.h"
#include "components/update_client/protocol_definition.h"
#include "components/update_client/protocol_parser.h"
#include "components/update_client/test_configurator.h"
#include "components/update_client/test_installer.h"
#include "components/update_client/test_utils.h"
#include "components/update_client/unzipper.h"
#include "components/update_client/update_client.h"
#include "components/update_client/update_client_errors.h"
#include "components/update_client/utils.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace update_client {

namespace {

constexpr std::string_view kDummyPayload = "dummy";
// SHA-256 of `kDummyPayload`.
constexpr char kDummyPayloadSha256[] =
    "b5a2c96250612366ea272ffac6d9744aaf4b45aacd96aa7cfcb931ee3b558259";

constexpr char kIhfoAppId[] = "ihfokbkgjpifnbbojhneepfflplebdkc";
constexpr char kIhfoV1CrxFileName[] = "ihfokbkgjpifnbbojhneepfflplebdkc_1.crx";
constexpr char kIhfoV2CrxFileName[] = "ihfokbkgjpifnbbojhneepfflplebdkc_2.crx";
constexpr char kIhfoV1CrxHash[] =
    "8f5aa190311237cae00675af87ff457f278cd1a05895470ac5d46647d4a3c2ea";
constexpr char kIhfoV2CrxHash[] =
    "c87d8742c3ff3d7a0cb6f3c91aa2fcf3dea63618086a7db1c5be5300e1d4d6b6";
constexpr int64_t kIhfoV1CrxSize = 54014;
constexpr int64_t kIhfoV2CrxSize = 54409;

class DeferredActionHandler : public ActionHandler {
 public:
  void Handle(const base::FilePath& /*action*/,
              const std::string& /*session_id*/,
              Callback callback) override {
    callback_ = std::move(callback);
    if (on_started_) {
      std::move(on_started_).Run();
    }
  }

  void WaitForStart() {
    if (callback_) {
      return;
    }
    base::RunLoop loop;
    on_started_ = loop.QuitClosure();
    loop.Run();
  }

  void Complete() {
    ASSERT_TRUE(callback_);
    std::move(callback_).Run(/*succeeded=*/true, /*error_code=*/0,
                             /*extra_code1=*/0);
  }

 private:
  ~DeferredActionHandler() override = default;

  base::OnceClosure on_started_;
  Callback callback_;
};

class RecordingDownloader : public CrxDownloader {
 public:
  bool started() const { return started_; }
  std::optional<CancelMode> cancelled_mode() const { return cancelled_mode_; }

 private:
  ~RecordingDownloader() override = default;

  CancelCallback DoStartDownload(const GURL& /*url*/) override {
    started_ = true;
    return base::BindOnce(&RecordingDownloader::CancelAttempt, this);
  }

  void CancelAttempt(CancelMode mode) {
    cancelled_mode_ = mode;
    const DownloadMetrics metrics = {
        .url = url(),
        .error = std::to_underlying(CrxDownloaderError::CANCELLED)};
    OnDownloadComplete(/*is_handled=*/true, {.error = metrics.error}, metrics);
  }

  bool started_ = false;
  std::optional<CancelMode> cancelled_mode_;
};

class RecordingDownloaderFactory : public CrxDownloaderFactory {
 public:
  explicit RecordingDownloaderFactory(
      scoped_refptr<RecordingDownloader> downloader,
      base::RepeatingCallback<void(bool)> on_make_downloader =
          base::DoNothing())
      : downloader_(std::move(downloader)),
        on_make_downloader_(std::move(on_make_downloader)) {}

  scoped_refptr<CrxDownloader> MakeCrxDownloader(
      const std::string& /*app_id*/,
      const std::string& /*prod_id*/,
      bool /*background_download_enabled*/,
      bool allow_updates_on_metered_connection) const override {
    on_make_downloader_.Run(allow_updates_on_metered_connection);
    return downloader_;
  }

 private:
  ~RecordingDownloaderFactory() override = default;

  scoped_refptr<RecordingDownloader> downloader_;
  base::RepeatingCallback<void(bool)> on_make_downloader_;
};

// Fails every unzip and xz decode operation without touching the filesystem.
class FailingUnzipper final : public Unzipper {
 public:
  FailingUnzipper() = default;
  FailingUnzipper(const FailingUnzipper&) = delete;
  FailingUnzipper& operator=(const FailingUnzipper&) = delete;
  ~FailingUnzipper() override = default;

  // Unzipper:
  void Unzip(const base::FilePath& /*zip_file*/,
             const base::FilePath& /*destination*/,
             UnzipCompleteCallback callback) override {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(std::move(callback), false));
  }

  base::OnceClosure DecodeXz(const base::FilePath& /*xz_file*/,
                             const base::FilePath& /*destination*/,
                             UnzipCompleteCallback callback) override {
    // `XzOperation` deletes the input file inside `callback`, so it must run on
    // a sequence that allows blocking.
    base::ThreadPool::PostTask(
        FROM_HERE,
        {base::MayBlock(), base::TaskShutdownBehavior::SKIP_ON_SHUTDOWN},
        base::BindOnce(std::move(callback), false));
    return base::DoNothing();
  }
};

// Creates `FailingUnzipper` instances.
class FailingUnzipperFactory final : public UnzipperFactory {
 public:
  FailingUnzipperFactory() = default;
  FailingUnzipperFactory(const FailingUnzipperFactory&) = delete;
  FailingUnzipperFactory& operator=(const FailingUnzipperFactory&) = delete;

  // UnzipperFactory:
  std::unique_ptr<Unzipper> Create() const override {
    return std::make_unique<FailingUnzipper>();
  }

 private:
  ~FailingUnzipperFactory() override = default;
};

// Completes each download with a dummy file inside a fresh subdirectory of
// `root_dir_`.
class FixedFileDownloader final : public CrxDownloader {
 public:
  explicit FixedFileDownloader(base::FilePath root_dir)
      : root_dir_(std::move(root_dir)) {}
  FixedFileDownloader(const FixedFileDownloader&) = delete;
  FixedFileDownloader& operator=(const FixedFileDownloader&) = delete;

 private:
  ~FixedFileDownloader() override = default;

  // CrxDownloader:
  CancelCallback DoStartDownload(const GURL& url) override {
    base::FilePath download_dir;
    EXPECT_TRUE(base::CreateTemporaryDirInDir(
        root_dir_, FILE_PATH_LITERAL("dl_"), &download_dir));
    base::FilePath file_path = download_dir.AppendASCII("payload");
    EXPECT_TRUE(base::WriteFile(file_path, kDummyPayload));
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&FixedFileDownloader::FinishDownload, this,
                                  url, file_path));
    return base::DoNothing();
  }

  void FinishDownload(const GURL& url, const base::FilePath& file_path) {
    OnDownloadComplete(/*is_handled=*/true, Result{.response = file_path},
                       DownloadMetrics{.url = url});
  }

  const base::FilePath root_dir_;
};

// Creates `FixedFileDownloader` instances rooted under `root_dir_`.
class FixedFileDownloaderFactory final : public CrxDownloaderFactory {
 public:
  explicit FixedFileDownloaderFactory(base::FilePath root_dir)
      : root_dir_(std::move(root_dir)) {}
  FixedFileDownloaderFactory(const FixedFileDownloaderFactory&) = delete;
  FixedFileDownloaderFactory& operator=(const FixedFileDownloaderFactory&) =
      delete;

  // CrxDownloaderFactory:
  scoped_refptr<CrxDownloader> MakeCrxDownloader(
      const std::string& /*app_id*/,
      const std::string& /*prod_id*/,
      bool /*background_download_enabled*/,
      bool /*allow_updates_on_metered_connection*/) const override {
    return base::MakeRefCounted<FixedFileDownloader>(root_dir_);
  }

 private:
  ~FixedFileDownloaderFactory() override = default;

  const base::FilePath root_dir_;
};

// Counts calls to each operation factory getter.
class CountingFactoryConfigurator final : public TestConfigurator {
 public:
  explicit CountingFactoryConfigurator(PrefService* pref_service)
      : TestConfigurator(pref_service) {}
  CountingFactoryConfigurator(const CountingFactoryConfigurator&) = delete;
  CountingFactoryConfigurator& operator=(const CountingFactoryConfigurator&) =
      delete;

  // Configurator:
  scoped_refptr<CrxDownloaderFactory> GetCrxDownloaderFactory() override {
    ++downloader_factory_calls_;
    return TestConfigurator::GetCrxDownloaderFactory();
  }

  scoped_refptr<UnzipperFactory> GetUnzipperFactory() override {
    ++unzipper_factory_calls_;
    // Call base to verify `sequence_checker_`.
    TestConfigurator::GetUnzipperFactory();
    return base::MakeRefCounted<FailingUnzipperFactory>();
  }

  scoped_refptr<PatcherFactory> GetPatcherFactory() override {
    ++patcher_factory_calls_;
    return TestConfigurator::GetPatcherFactory();
  }

  int downloader_factory_calls() const { return downloader_factory_calls_; }
  int unzipper_factory_calls() const { return unzipper_factory_calls_; }
  int patcher_factory_calls() const { return patcher_factory_calls_; }

 private:
  ~CountingFactoryConfigurator() override = default;

  int downloader_factory_calls_ = 0;
  int unzipper_factory_calls_ = 0;
  int patcher_factory_calls_ = 0;
};

ProtocolParser::Pipeline MakeAllOpsPipeline(const std::string& pipeline_id,
                                            const std::string& crx_hash) {
  return {
      .pipeline_id = pipeline_id,
      .operations =
          {
              {.type = "download",
               .sha256_out = std::string(64, 'a'),
               .size = 10,
               .urls = {GURL("http://localhost/download/file.crx")}},
              {.type = "puff",
               .sha256_out = std::string(64, 'b'),
               .sha256_previous = std::string(64, '0')},
              {.type = "xz"},
              {.type = "zucc",
               .sha256_out = std::string(64, 'c'),
               .sha256_previous = std::string(64, '0')},
              {.type = "crx3", .sha256_in = crx_hash},
              {.type = "run", .path = "action"},
          },
  };
}

class FileServingDownloader : public CrxDownloader {
 public:
  FileServingDownloader(const base::FilePath& temp_root,
                        base::flat_map<GURL, std::string> url_to_test_file,
                        base::RepeatingCallback<void(const GURL&)> on_download)
      : temp_root_(temp_root),
        url_to_test_file_(std::move(url_to_test_file)),
        on_download_(std::move(on_download)) {}

 private:
  ~FileServingDownloader() override = default;

  CancelCallback DoStartDownload(const GURL& url) override {
    on_download_.Run(url);
    const auto it = url_to_test_file_.find(url);
    if (it == url_to_test_file_.end()) {
      ADD_FAILURE() << "Unexpected URL: " << url;
      main_task_runner()->PostTask(
          FROM_HERE, base::BindOnce(&FileServingDownloader::Complete, this,
                                    Result{.error = -1},
                                    DownloadMetrics{.url = url, .error = -1}));
      return base::DoNothing();
    }
    base::FilePath download_dir;
    EXPECT_TRUE(base::CreateTemporaryDirInDir(
        temp_root_, FILE_PATH_LITERAL("dl_"), &download_dir));
    base::FilePath dest = download_dir.AppendUTF8(it->second);
    EXPECT_TRUE(base::CopyFile(GetTestFilePath(it->second), dest));
    main_task_runner()->PostTask(
        FROM_HERE, base::BindOnce(&FileServingDownloader::Complete, this,
                                  Result{.response = dest},
                                  DownloadMetrics{.url = url, .error = 0}));
    return base::DoNothing();
  }

  void Complete(const Result& result, const DownloadMetrics& metrics) {
    OnDownloadComplete(/*is_handled=*/true, result, metrics);
  }

  const base::FilePath temp_root_;
  const base::flat_map<GURL, std::string> url_to_test_file_;
  const base::RepeatingCallback<void(const GURL&)> on_download_;
};

class FileServingDownloaderFactory : public CrxDownloaderFactory {
 public:
  FileServingDownloaderFactory(
      const base::FilePath& temp_root,
      base::flat_map<GURL, std::string> url_to_test_file,
      base::RepeatingCallback<void(const GURL&)> on_download)
      : temp_root_(temp_root),
        url_to_test_file_(std::move(url_to_test_file)),
        on_download_(std::move(on_download)) {}

  scoped_refptr<CrxDownloader> MakeCrxDownloader(
      const std::string& /*app_id*/,
      const std::string& /*prod_id*/,
      bool /*background_download_enabled*/,
      bool /*allow_updates_on_metered_connection*/) const override {
    return base::MakeRefCounted<FileServingDownloader>(
        temp_root_, url_to_test_file_, on_download_);
  }

 private:
  ~FileServingDownloaderFactory() override = default;

  const base::FilePath temp_root_;
  const base::flat_map<GURL, std::string> url_to_test_file_;
  const base::RepeatingCallback<void(const GURL&)> on_download_;
};

class FakeXzUnzipper : public Unzipper {
 public:
  FakeXzUnzipper(std::unique_ptr<Unzipper> real_unzipper,
                 base::FilePath decoded_xz_source)
      : real_unzipper_(std::move(real_unzipper)),
        decoded_xz_source_(std::move(decoded_xz_source)) {}
  FakeXzUnzipper(const FakeXzUnzipper&) = delete;
  FakeXzUnzipper& operator=(const FakeXzUnzipper&) = delete;

  void Unzip(const base::FilePath& zip_file,
             const base::FilePath& destination,
             UnzipCompleteCallback callback) override {
    real_unzipper_->Unzip(zip_file, destination, std::move(callback));
  }

  base::OnceClosure DecodeXz(const base::FilePath& /*xz_file*/,
                             const base::FilePath& destination,
                             UnzipCompleteCallback callback) override {
    base::ThreadPool::PostTask(
        FROM_HERE, {base::MayBlock()},
        base::BindOnce(&base::CopyFile, decoded_xz_source_, destination)
            .Then(std::move(callback)));
    return base::DoNothing();
  }

 private:
  std::unique_ptr<Unzipper> real_unzipper_;
  const base::FilePath decoded_xz_source_;
};

class FakeXzUnzipperFactory : public UnzipperFactory {
 public:
  FakeXzUnzipperFactory(scoped_refptr<UnzipperFactory> real_factory,
                        base::FilePath decoded_xz_source)
      : real_factory_(std::move(real_factory)),
        decoded_xz_source_(std::move(decoded_xz_source)) {}
  FakeXzUnzipperFactory(const FakeXzUnzipperFactory&) = delete;
  FakeXzUnzipperFactory& operator=(const FakeXzUnzipperFactory&) = delete;

  std::unique_ptr<Unzipper> Create() const override {
    return std::make_unique<FakeXzUnzipper>(real_factory_->Create(),
                                            decoded_xz_source_);
  }

 private:
  ~FakeXzUnzipperFactory() override = default;

  const scoped_refptr<UnzipperFactory> real_factory_;
  const base::FilePath decoded_xz_source_;
};

class SelfCancellingDownloader final : public CrxDownloader {
 public:
  SelfCancellingDownloader(int extra_code1,
                           base::RepeatingCallback<void(const GURL&)> on_start)
      : extra_code1_(extra_code1), on_start_(std::move(on_start)) {}

 private:
  ~SelfCancellingDownloader() override = default;

  CancelCallback DoStartDownload(const GURL& url) override {
    on_start_.Run(url);
    const int cancelled = std::to_underlying(CrxDownloaderError::CANCELLED);
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(&SelfCancellingDownloader::OnDownloadComplete, this,
                       /*is_handled=*/true,
                       Result{.error = cancelled, .extra_code1 = extra_code1_},
                       DownloadMetrics{.url = url, .error = extra_code1_}));
    return base::DoNothing();
  }

  const int extra_code1_;
  const base::RepeatingCallback<void(const GURL&)> on_start_;
};

class SelfCancellingDownloaderFactory final : public CrxDownloaderFactory {
 public:
  SelfCancellingDownloaderFactory(
      int extra_code1,
      base::RepeatingCallback<void(const GURL&)> on_start)
      : extra_code1_(extra_code1), on_start_(std::move(on_start)) {}

  scoped_refptr<CrxDownloader> MakeCrxDownloader(
      const std::string& /*app_id*/,
      const std::string& /*prod_id*/,
      bool /*background_download_enabled*/,
      bool /*allow_updates_on_metered_connection*/) const override {
    return base::MakeRefCounted<SelfCancellingDownloader>(extra_code1_,
                                                          on_start_);
  }

 private:
  ~SelfCancellingDownloaderFactory() override = default;

  const int extra_code1_;
  const base::RepeatingCallback<void(const GURL&)> on_start_;
};

}  // namespace

class PipelineTest : public testing::Test {
 public:
  PipelineTest() { RegisterPersistedDataPrefs(pref_->registry()); }

  void SetUp() override {
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
    config_ = base::MakeRefCounted<TestConfigurator>(pref_.get());
    downloader_ = base::MakeRefCounted<RecordingDownloader>();
    config_->SetCrxDownloaderFactory(
        base::MakeRefCounted<RecordingDownloaderFactory>(downloader_));
    action_handler_ = base::MakeRefCounted<DeferredActionHandler>();
  }

  CancelCallback StartPipeline(
      base::OnceCallback<void(const CategorizedError&)> done_callback) {
    const ProtocolParser::App app = {
        .status = "ok",
        .pipelines = {{
            .pipeline_id = "p1",
            .operations =
                {
                    {.type = "run", .path = "action"},
                    {.type = "download",
                     .sha256_out = std::string(64, 'a'),
                     .size = 10,
                     .urls = {GURL("http://localhost/download/file.crx")}},
                    {.type = "crx3", .sha256_in = std::string(64, 'a')},
                },
        }},
    };

    auto start_callback = BuildPipeline(
        config_, base::MakeRefCounted<CrxCache>(std::nullopt), app,
        /*is_foreground=*/true);
    EXPECT_TRUE(start_callback.has_value());
    return std::move(*start_callback).Run(std::move(done_callback));
  }

  base::expected<PipelineStartCallback, CategorizedError> BuildPipeline(
      scoped_refptr<Configurator> config,
      scoped_refptr<CrxCache> crx_cache,
      const ProtocolParser::App& app,
      bool is_foreground = false,
      bool allow_updates_on_metered_connection = true) {
    base::test::TestFuture<
        base::expected<PipelineStartCallback, CategorizedError>>
        pipeline_future;
    MakePipeline(
        std::move(config),
        base::BindRepeating(
            [](const base::FilePath&) -> int64_t { return 1 << 20; }),
        is_foreground, allow_updates_on_metered_connection, "session_id",
        std::move(crx_cache), crx_file::VerifierFormat::CRX3, "appid",
        std::vector<uint8_t>{},
        /*install_data_index=*/"",
        base::MakeRefCounted<ReadOnlyTestInstaller>(temp_dir_.GetPath()),
        base::DoNothing(), base::DoNothing(), base::DoNothing(),
        base::DoNothing(), base::DoNothing(), action_handler_, app,
        pipeline_future.GetCallback());
    return pipeline_future.Take();
  }

  CategorizedError RunIhfoPipelines(
      scoped_refptr<CrxCache> cache,
      scoped_refptr<TestInstaller> installer,
      std::vector<ProtocolParser::Pipeline> pipelines) {
    const ProtocolParser::App app = {.status = "ok",
                                     .pipelines = std::move(pipelines)};

    base::test::TestFuture<
        base::expected<PipelineStartCallback, CategorizedError>>
        pipeline_future;
    MakePipeline(
        config_, base::BindRepeating([](const base::FilePath&) -> int64_t {
          return 1 << 20;
        }),
        /*is_foreground=*/true, /*allow_updates_on_metered_connection=*/true,
        "session_id", std::move(cache), crx_file::VerifierFormat::CRX3,
        kIhfoAppId, base::ToVector(ihfo_hash),
        /*install_data_index=*/"", std::move(installer), base::DoNothing(),
        base::BindLambdaForTesting([this](base::DictValue event) {
          events_.push_back(std::move(event));
        }),
        base::DoNothing(), base::DoNothing(), base::DoNothing(),
        action_handler_, app, pipeline_future.GetCallback());
    auto start_callback = pipeline_future.Take();
    if (!start_callback.has_value()) {
      ADD_FAILURE() << "MakePipeline failed";
      return start_callback.error();
    }
    base::test::TestFuture<CategorizedError> done;
    std::move(*start_callback).Run(done.GetCallback<const CategorizedError&>());
    return done.Get();
  }

 protected:
  // `temp_dir_` must outlive `task_environment_` so ThreadPool cache teardown
  // finishes before the directory is deleted.
  base::ScopedTempDir temp_dir_;
  std::vector<GURL> downloaded_urls_;
  std::vector<base::DictValue> events_;
  base::test::TaskEnvironment task_environment_;
  std::unique_ptr<TestingPrefServiceSimple> pref_ =
      std::make_unique<TestingPrefServiceSimple>();
  scoped_refptr<TestConfigurator> config_;
  scoped_refptr<RecordingDownloader> downloader_;
  scoped_refptr<DeferredActionHandler> action_handler_;
};

TEST_F(PipelineTest, CancelDuringRunActionSkipsDownload) {
  base::test::TestFuture<CategorizedError> done;
  CancelCallback cancel =
      StartPipeline(done.GetCallback<const CategorizedError&>());
  action_handler_->WaitForStart();

  std::move(cancel).Run(CancelMode::kKeepPartialDownload);
  action_handler_->Complete();

  const CategorizedError error = done.Get();
  EXPECT_EQ(error.category, ErrorCategory::kService);
  EXPECT_EQ(error.code, std::to_underlying(ServiceError::CANCELLED));
  EXPECT_FALSE(downloader_->started());
}

TEST_F(PipelineTest, CancelWhileDownloadCacheCheckPending) {
  base::test::TestFuture<CategorizedError> done;
  CancelCallback cancel =
      StartPipeline(done.GetCallback<const CategorizedError&>());
  action_handler_->WaitForStart();

  // Complete() advances the pipeline to the download's async cache lookup.
  action_handler_->Complete();
  ASSERT_FALSE(downloader_->started());

  std::move(cancel).Run(CancelMode::kKeepPartialDownload);
  const CategorizedError error = done.Get();

  // SkipIfCached() currently starts the wrapped operation even when already
  // cancelled (current behavior, not a requirement).
  EXPECT_TRUE(downloader_->started());
  EXPECT_EQ(downloader_->cancelled_mode(), CancelMode::kKeepPartialDownload);
  EXPECT_EQ(error.category, ErrorCategory::kService);
  EXPECT_EQ(error.code, std::to_underlying(ServiceError::CANCELLED));
}

TEST_F(PipelineTest, MakePipelineDoesNotQueryOperationFactories) {
  auto counting_config =
      base::MakeRefCounted<CountingFactoryConfigurator>(pref_.get());

  const ProtocolParser::App app = {
      .status = "ok",
      .pipelines = {MakeAllOpsPipeline("primary", std::string(64, 'c')),
                    MakeAllOpsPipeline("fallback", std::string(64, 'd'))},
  };

  auto start_callback = BuildPipeline(
      counting_config, base::MakeRefCounted<CrxCache>(std::nullopt), app);
  EXPECT_TRUE(start_callback.has_value());
  EXPECT_EQ(counting_config->downloader_factory_calls(), 0);
  EXPECT_EQ(counting_config->unzipper_factory_calls(), 0);
  EXPECT_EQ(counting_config->patcher_factory_calls(), 0);
}

TEST_F(PipelineTest, UnusedFallbackPipelineDoesNotQueryOperationFactories) {
  auto counting_config =
      base::MakeRefCounted<CountingFactoryConfigurator>(pref_.get());

  const ProtocolParser::App app = {
      .status = "ok",
      .pipelines =
          {
              {.pipeline_id = "primary",
               .operations = {{.type = "run", .path = "action"}}},
              MakeAllOpsPipeline("fallback", std::string(64, 'c')),
          },
  };

  auto start_callback = BuildPipeline(
      counting_config, base::MakeRefCounted<CrxCache>(std::nullopt), app);
  ASSERT_TRUE(start_callback.has_value());

  base::test::TestFuture<CategorizedError> done;
  std::move(*start_callback).Run(done.GetCallback<const CategorizedError&>());
  action_handler_->WaitForStart();
  action_handler_->Complete();

  EXPECT_EQ(done.Get().category, ErrorCategory::kNone);
  EXPECT_EQ(counting_config->downloader_factory_calls(), 0);
  EXPECT_EQ(counting_config->unzipper_factory_calls(), 0);
  EXPECT_EQ(counting_config->patcher_factory_calls(), 0);
}

TEST_F(PipelineTest, CachedOperationsDoNotQueryOperationFactories) {
  const std::string crx_hash(64, 'c');
  base::FilePath src_dir = temp_dir_.GetPath().AppendASCII("src");
  ASSERT_TRUE(base::CreateDirectory(src_dir));
  base::FilePath src_file = src_dir.AppendASCII("cached.crx");
  ASSERT_TRUE(base::WriteFile(src_file, "not a crx"));

  auto crx_cache =
      base::MakeRefCounted<CrxCache>(temp_dir_.GetPath().AppendASCII("cache"));
  base::test::TestFuture<base::expected<base::FilePath, UnpackerError>>
      put_future;
  crx_cache->Put(src_file, "appid", crx_hash, put_future.GetCallback());
  ASSERT_TRUE(put_future.Get().has_value());

  auto counting_config =
      base::MakeRefCounted<CountingFactoryConfigurator>(pref_.get());
  const ProtocolParser::App app = {
      .status = "ok",
      .pipelines = {MakeAllOpsPipeline("primary", crx_hash)},
  };

  auto start_callback = BuildPipeline(counting_config, crx_cache, app);
  ASSERT_TRUE(start_callback.has_value());
  EXPECT_EQ(counting_config->downloader_factory_calls(), 0);
  EXPECT_EQ(counting_config->unzipper_factory_calls(), 0);
  EXPECT_EQ(counting_config->patcher_factory_calls(), 0);

  base::test::TestFuture<CategorizedError> done;
  std::move(*start_callback).Run(done.GetCallback<const CategorizedError&>());
  ASSERT_TRUE(done.Wait());

  // `download`, `puff`, `xz`, and `zucc` were skipped via `CrxCache`, so only
  // `crx3` queried `GetUnzipperFactory()`.
  EXPECT_EQ(counting_config->downloader_factory_calls(), 0);
  EXPECT_EQ(counting_config->patcher_factory_calls(), 0);
  EXPECT_EQ(counting_config->unzipper_factory_calls(), 1);
}

TEST_F(PipelineTest, RunningOperationsQueryDeferredFactories) {
  auto counting_config =
      base::MakeRefCounted<CountingFactoryConfigurator>(pref_.get());
  counting_config->SetCrxDownloaderFactory(
      base::MakeRefCounted<FixedFileDownloaderFactory>(temp_dir_.GetPath()));

  auto run_with_op = [&](ProtocolParser::Operation op) {
    const ProtocolParser::App app = {
        .status = "ok",
        .pipelines = {{
            .pipeline_id = "p1",
            .operations =
                {
                    {.type = "download",
                     .sha256_out = kDummyPayloadSha256,
                     .size = static_cast<int64_t>(kDummyPayload.size()),
                     .urls = {GURL("http://localhost/download/file.crx")}},
                    std::move(op),
                },
        }},
    };

    auto start_callback = BuildPipeline(
        counting_config, base::MakeRefCounted<CrxCache>(std::nullopt), app);
    ASSERT_TRUE(start_callback.has_value());
    base::test::TestFuture<CategorizedError> done;
    std::move(*start_callback).Run(done.GetCallback<const CategorizedError&>());
    ASSERT_TRUE(done.Wait());
    EXPECT_NE(done.Get().category, ErrorCategory::kDownload);
  };

  ASSERT_NO_FATAL_FAILURE(
      run_with_op({.type = "puff",
                   .sha256_out = std::string(64, 'b'),
                   .sha256_previous = std::string(64, '0')}));
  EXPECT_EQ(counting_config->downloader_factory_calls(), 1);
  EXPECT_EQ(counting_config->patcher_factory_calls(), 1);
  EXPECT_EQ(counting_config->unzipper_factory_calls(), 0);

  ASSERT_NO_FATAL_FAILURE(run_with_op({.type = "xz"}));
  EXPECT_EQ(counting_config->downloader_factory_calls(), 2);
  EXPECT_EQ(counting_config->patcher_factory_calls(), 1);
  EXPECT_EQ(counting_config->unzipper_factory_calls(), 1);

  ASSERT_NO_FATAL_FAILURE(
      run_with_op({.type = "zucc",
                   .sha256_out = std::string(64, 'c'),
                   .sha256_previous = std::string(64, '0')}));
  EXPECT_EQ(counting_config->downloader_factory_calls(), 3);
  EXPECT_EQ(counting_config->patcher_factory_calls(), 2);
  EXPECT_EQ(counting_config->unzipper_factory_calls(), 1);

  ASSERT_NO_FATAL_FAILURE(
      run_with_op({.type = "crx3", .sha256_in = std::string(64, 'c')}));
  EXPECT_EQ(counting_config->downloader_factory_calls(), 4);
  EXPECT_EQ(counting_config->patcher_factory_calls(), 2);
  EXPECT_EQ(counting_config->unzipper_factory_calls(), 2);
}

TEST_F(PipelineTest, SpaceCheckUsesConfiguredDownloadCacheRoot) {
  base::ScopedTempDir cache_dir;
  ASSERT_TRUE(cache_dir.CreateUniqueTempDir());
  config_->SetDownloadCacheRoot(cache_dir.GetPath());

  const base::FilePath matching_partial =
      GetPartialDownloadDir(cache_dir.GetPath(), "appid", kDummyPayloadSha256)
          .Append(kPartialPayloadFileName);
  const base::FilePath expired_partial =
      GetPartialDownloadDir(cache_dir.GetPath(), "appid", std::string(64, 'e'))
          .Append(kPartialPayloadFileName);
  ASSERT_TRUE(base::CreateDirectory(matching_partial.DirName()));
  ASSERT_TRUE(base::CreateDirectory(expired_partial.DirName()));
  ASSERT_TRUE(base::WriteFile(matching_partial, "m"));
  ASSERT_TRUE(base::WriteFile(expired_partial, "expired"));
  const base::Time expired_time =
      base::Time::Now() - kPartialDownloadTtl - base::Hours(1);
  ASSERT_TRUE(base::TouchFile(expired_partial, expired_time, expired_time));

  const ProtocolParser::App app = {
      .status = "ok",
      .pipelines = {{
          .pipeline_id = "p1",
          .operations =
              {
                  {.type = "download",
                   .sha256_out = kDummyPayloadSha256,
                   .size = 5000,
                   .urls = {GURL("http://localhost/download/file.crx")}},
                  {.type = "crx3",
                   .sha256_in = kDummyPayloadSha256,
                   .size = 5000},
              },
      }},
  };

  auto get_available_space = base::BindLambdaForTesting(
      [expired_partial](const base::FilePath&) -> int64_t {
        return base::PathExists(expired_partial) ? 8000 : 15000;
      });

  base::test::TestFuture<
      base::expected<PipelineStartCallback, CategorizedError>>
      pipeline_future;
  MakePipeline(config_, get_available_space, /*is_foreground=*/false,
               /*allow_updates_on_metered_connection=*/true, "session_id",
               base::MakeRefCounted<CrxCache>(std::nullopt),
               crx_file::VerifierFormat::CRX3, "appid", std::vector<uint8_t>{},
               /*install_data_index=*/"",
               base::MakeRefCounted<ReadOnlyTestInstaller>(temp_dir_.GetPath()),
               base::DoNothing(), base::DoNothing(), base::DoNothing(),
               base::DoNothing(), base::DoNothing(), action_handler_, app,
               pipeline_future.GetCallback());
  auto start_callback = pipeline_future.Take();
  ASSERT_TRUE(start_callback.has_value());

  base::test::TestFuture<CategorizedError> done;
  CancelCallback cancel = std::move(*start_callback)
                              .Run(done.GetCallback<const CategorizedError&>());
  ASSERT_TRUE(base::test::RunUntil([&] { return downloader_->started(); }));
  std::move(cancel).Run(CancelMode::kKeepPartialDownload);
  ASSERT_TRUE(done.Wait());

  EXPECT_FALSE(base::PathExists(expired_partial));
  EXPECT_TRUE(base::PathExists(matching_partial));
}

TEST_F(PipelineTest, DiffPipelineSpaceCheckPreservesFullFallbackPartial) {
  const std::optional<base::FilePath> temp_root = GetTempDirectory();
  ASSERT_TRUE(temp_root.has_value());
  base::ScopedTempDir cache_dir;
  ASSERT_TRUE(cache_dir.CreateUniqueTempDirUnderPath(*temp_root));
  config_->SetDownloadCacheRoot(cache_dir.GetPath());

  const base::FilePath full_partial =
      GetPartialDownloadDir(cache_dir.GetPath(), "appid", kDummyPayloadSha256)
          .Append(kPartialPayloadFileName);
  ASSERT_TRUE(base::CreateDirectory(full_partial.DirName()));
  ASSERT_TRUE(base::WriteFile(full_partial, std::string(3000, 'f')));

  const std::string diff_hash(64, 'b');
  const ProtocolParser::App app = {
      .status = "ok",
      .pipelines =
          {
              {
                  .pipeline_id = "diff",
                  .operations =
                      {
                          {.type = "download",
                           .sha256_out = diff_hash,
                           .size = 1000,
                           .urls = {GURL(
                               "http://localhost/download/diff.crx")}},
                          {.type = "puff",
                           .sha256_out = kDummyPayloadSha256,
                           .sha256_previous = kDummyPayloadSha256},
                          {.type = "crx3",
                           .sha256_in = kDummyPayloadSha256,
                           .size = 5000},
                      },
              },
              {
                  .pipeline_id = "full",
                  .operations =
                      {
                          {.type = "download",
                           .sha256_out = kDummyPayloadSha256,
                           .size = 5000,
                           .urls = {GURL(
                               "http://localhost/download/full.crx")}},
                          {.type = "crx3",
                           .sha256_in = kDummyPayloadSha256,
                           .size = 5000},
                      },
              },
          },
  };

  // Available is 9000: the "diff" pipeline needs 11000 and fails space check,
  // preserving `full_partial` (3000 bytes) even though deleting it would close
  // the 2000-byte gap. The "full" pipeline then falls back and credits it
  // (10000 - 3000 = 7000 <= 9000).
  auto get_available_space = base::BindRepeating(
      [](const base::FilePath&) -> int64_t { return 9000; });

  base::test::TestFuture<
      base::expected<PipelineStartCallback, CategorizedError>>
      pipeline_future;
  MakePipeline(config_, get_available_space, /*is_foreground=*/false,
               /*allow_updates_on_metered_connection=*/true, "session_id",
               base::MakeRefCounted<CrxCache>(std::nullopt),
               crx_file::VerifierFormat::CRX3, "appid", std::vector<uint8_t>{},
               /*install_data_index=*/"",
               base::MakeRefCounted<ReadOnlyTestInstaller>(temp_dir_.GetPath()),
               base::DoNothing(), base::DoNothing(), base::DoNothing(),
               base::DoNothing(), base::DoNothing(), action_handler_, app,
               pipeline_future.GetCallback());
  auto start_callback = pipeline_future.Take();
  ASSERT_TRUE(start_callback.has_value());

  base::test::TestFuture<CategorizedError> done;
  CancelCallback cancel = std::move(*start_callback)
                              .Run(done.GetCallback<const CategorizedError&>());
  ASSERT_TRUE(base::test::RunUntil([&] { return downloader_->started(); }));
  std::move(cancel).Run(CancelMode::kKeepPartialDownload);
  ASSERT_TRUE(done.Wait());

  EXPECT_TRUE(base::PathExists(full_partial));
}

TEST_F(PipelineTest, FullFallbackSpaceCheckReclaimsFailedDiffPartial) {
  const std::optional<base::FilePath> temp_root = GetTempDirectory();
  ASSERT_TRUE(temp_root.has_value());
  base::ScopedTempDir cache_dir;
  ASSERT_TRUE(cache_dir.CreateUniqueTempDirUnderPath(*temp_root));
  config_->SetDownloadCacheRoot(cache_dir.GetPath());

  const std::string diff_hash(64, 'b');
  const base::FilePath diff_partial =
      GetPartialDownloadDir(cache_dir.GetPath(), "appid", diff_hash)
          .Append(kPartialPayloadFileName);
  ASSERT_TRUE(base::CreateDirectory(diff_partial.DirName()));
  ASSERT_TRUE(base::WriteFile(diff_partial, std::string(3000, 'b')));

  const ProtocolParser::App app = {
      .status = "ok",
      .pipelines =
          {
              {
                  .pipeline_id = "diff",
                  .operations =
                      {
                          {.type = "download",
                           .sha256_out = diff_hash,
                           .size = 4000,
                           .urls = {GURL(
                               "http://localhost/download/diff.crx")}},
                          {.type = "puff",
                           .sha256_out = kDummyPayloadSha256,
                           .sha256_previous = kDummyPayloadSha256},
                          {.type = "crx3",
                           .sha256_in = kDummyPayloadSha256,
                           .size = 5000},
                      },
              },
              {
                  .pipeline_id = "full",
                  .operations =
                      {
                          {.type = "download",
                           .sha256_out = kDummyPayloadSha256,
                           .size = 5000,
                           .urls = {GURL(
                               "http://localhost/download/full.crx")}},
                          {.type = "crx3",
                           .sha256_in = kDummyPayloadSha256,
                           .size = 5000},
                      },
              },
          },
  };

  auto get_available_space = base::BindLambdaForTesting(
      [diff_partial](const base::FilePath&) -> int64_t {
        return base::PathExists(diff_partial) ? 8000 : 11000;
      });

  base::test::TestFuture<
      base::expected<PipelineStartCallback, CategorizedError>>
      pipeline_future;
  MakePipeline(config_, get_available_space, /*is_foreground=*/false,
               /*allow_updates_on_metered_connection=*/true, "session_id",
               base::MakeRefCounted<CrxCache>(std::nullopt),
               crx_file::VerifierFormat::CRX3, "appid", std::vector<uint8_t>{},
               /*install_data_index=*/"",
               base::MakeRefCounted<ReadOnlyTestInstaller>(temp_dir_.GetPath()),
               base::DoNothing(), base::DoNothing(), base::DoNothing(),
               base::DoNothing(), base::DoNothing(), action_handler_, app,
               pipeline_future.GetCallback());
  auto start_callback = pipeline_future.Take();
  ASSERT_TRUE(start_callback.has_value());

  base::test::TestFuture<CategorizedError> done;
  CancelCallback cancel = std::move(*start_callback)
                              .Run(done.GetCallback<const CategorizedError&>());
  ASSERT_TRUE(base::test::RunUntil([&] { return downloader_->started(); }));
  std::move(cancel).Run(CancelMode::kKeepPartialDownload);
  ASSERT_TRUE(done.Wait());

  EXPECT_FALSE(base::PathExists(diff_partial));
}

TEST_F(PipelineTest, FallbackToFullSucceedsWhenCrx3HashMismatches) {
  const GURL bad_url("http://localhost/download/v1_instead_of_v2.crx");
  const GURL full_url("http://localhost/download/v2.crx");

  config_->SetCrxDownloaderFactory(
      base::MakeRefCounted<FileServingDownloaderFactory>(
          temp_dir_.GetPath(),
          base::flat_map<GURL, std::string>{
              {bad_url, kIhfoV1CrxFileName},
              {full_url, kIhfoV2CrxFileName},
          },
          base::BindLambdaForTesting(
              [this](const GURL& url) { downloaded_urls_.push_back(url); })));

  // First pipeline produces v1 while `crx3` requires v2's hash. Fallback
  // pipeline downloads and installs v2.
  auto cache = base::MakeRefCounted<CrxCache>(
      temp_dir_.GetPath().Append(FILE_PATH_LITERAL("cache")));
  auto installer = base::MakeRefCounted<TestInstaller>();
  const CategorizedError error = RunIhfoPipelines(
      cache, installer,
      {
          {
              .pipeline_id = "bad",
              .operations =
                  {
                      {.type = "download",
                       .sha256_out = kIhfoV1CrxHash,
                       .size = kIhfoV1CrxSize,
                       .urls = {bad_url}},
                      {.type = "crx3", .sha256_in = kIhfoV2CrxHash},
                  },
          },
          {
              .pipeline_id = "full",
              .operations =
                  {
                      {.type = "download",
                       .sha256_out = kIhfoV2CrxHash,
                       .size = kIhfoV2CrxSize,
                       .urls = {full_url}},
                      {.type = "crx3", .sha256_in = kIhfoV2CrxHash},
                  },
          },
      });

  EXPECT_EQ(error.category, ErrorCategory::kNone);
  EXPECT_EQ(installer->install_count(), 1);
  ASSERT_EQ(downloaded_urls_.size(), 2u);
  EXPECT_EQ(downloaded_urls_[0], bad_url);
  EXPECT_EQ(downloaded_urls_[1], full_url);

  const auto cached = GetFromCache(cache, kIhfoV2CrxHash);
  ASSERT_TRUE(cached.has_value());
  EXPECT_TRUE(
      base::ContentsEqual(GetTestFilePath(kIhfoV2CrxFileName), cached.value()));
}

TEST_F(PipelineTest, FallbackToFullSucceedsWhenXzCrx3HashMismatches) {
  const GURL xz_url("http://localhost/download/v1_instead_of_v2.crx.xz");
  const GURL full_url("http://localhost/download/v2.crx");

  config_->SetCrxDownloaderFactory(
      base::MakeRefCounted<FileServingDownloaderFactory>(
          temp_dir_.GetPath(),
          base::flat_map<GURL, std::string>{
              {xz_url, kIhfoV1CrxFileName},
              {full_url, kIhfoV2CrxFileName},
          },
          base::BindLambdaForTesting(
              [this](const GURL& url) { downloaded_urls_.push_back(url); })));
  config_->SetUnzipperFactory(base::MakeRefCounted<FakeXzUnzipperFactory>(
      config_->GetUnzipperFactory(), GetTestFilePath(kIhfoV1CrxFileName)));

  // First pipeline downloads an `xz` payload whose decoded CRX is v1 while
  // `crx3` requires v2's hash. Fallback pipeline downloads and installs v2.
  auto cache = base::MakeRefCounted<CrxCache>(
      temp_dir_.GetPath().Append(FILE_PATH_LITERAL("cache")));
  auto installer = base::MakeRefCounted<TestInstaller>();
  const CategorizedError error = RunIhfoPipelines(
      cache, installer,
      {
          {
              .pipeline_id = "xz",
              .operations =
                  {
                      {.type = "download",
                       .sha256_out = kIhfoV1CrxHash,
                       .size = kIhfoV1CrxSize,
                       .urls = {xz_url}},
                      {.type = "xz"},
                      {.type = "crx3", .sha256_in = kIhfoV2CrxHash},
                  },
          },
          {
              .pipeline_id = "full",
              .operations =
                  {
                      {.type = "download",
                       .sha256_out = kIhfoV2CrxHash,
                       .size = kIhfoV2CrxSize,
                       .urls = {full_url}},
                      {.type = "crx3", .sha256_in = kIhfoV2CrxHash},
                  },
          },
      });

  EXPECT_EQ(error.category, ErrorCategory::kNone);
  EXPECT_EQ(installer->install_count(), 1);
  ASSERT_EQ(downloaded_urls_.size(), 2u);
  EXPECT_EQ(downloaded_urls_[0], xz_url);
  EXPECT_EQ(downloaded_urls_[1], full_url);

  const base::DictValue* xz_crx3_error_event = nullptr;
  for (const base::DictValue& event : events_) {
    const std::string* pipeline_id = event.FindString("pipeline_id");
    if (pipeline_id && *pipeline_id == "xz" &&
        event.FindInt("eventtype") == protocol_request::kEventCrx3) {
      xz_crx3_error_event = &event;
      break;
    }
  }
  ASSERT_TRUE(xz_crx3_error_event);
  EXPECT_EQ(xz_crx3_error_event->FindInt("eventresult"),
            protocol_request::kEventResultError);
  EXPECT_EQ(xz_crx3_error_event->FindInt("errorcat"),
            std::to_underlying(ErrorCategory::kUnpack));
  EXPECT_EQ(xz_crx3_error_event->FindInt("errorcode"),
            std::to_underlying(UnpackerError::kInvalidFile));
  EXPECT_EQ(
      xz_crx3_error_event->FindInt("extracode1"),
      std::to_underlying(crx_file::VerifierResult::ERROR_FILE_HASH_FAILED));

  const auto cached_v2 = GetFromCache(cache, kIhfoV2CrxHash);
  ASSERT_TRUE(cached_v2.has_value());
  EXPECT_TRUE(base::ContentsEqual(GetTestFilePath(kIhfoV2CrxFileName),
                                  cached_v2.value()));
  const auto cached_v1 = GetFromCache(cache, kIhfoV1CrxHash);
  ASSERT_FALSE(cached_v1.has_value());
  EXPECT_EQ(cached_v1.error(), UnpackerError::kCrxCacheFileNotCached);
}

TEST_F(PipelineTest, CorruptedCachedFileEvictedAndFallsBackToFull) {
  const GURL first_url("http://localhost/download/unused_first.crx");
  const GURL full_url("http://localhost/download/v2.crx");

  config_->SetCrxDownloaderFactory(
      base::MakeRefCounted<FileServingDownloaderFactory>(
          temp_dir_.GetPath(),
          base::flat_map<GURL, std::string>{
              {first_url, kIhfoV1CrxFileName},
              {full_url, kIhfoV2CrxFileName},
          },
          base::BindLambdaForTesting(
              [this](const GURL& url) { downloaded_urls_.push_back(url); })));

  auto cache = base::MakeRefCounted<CrxCache>(
      temp_dir_.GetPath().Append(FILE_PATH_LITERAL("cache")));
  // Pre-seed the cache with v1 stored under v2's hash.
  {
    const base::FilePath staging_dir =
        temp_dir_.GetPath().Append(FILE_PATH_LITERAL("seed_staging"));
    ASSERT_TRUE(base::CreateDirectory(staging_dir));
    const base::FilePath staged_v1 =
        staging_dir.Append(FILE_PATH_LITERAL("v1.crx"));
    ASSERT_TRUE(base::CopyFile(GetTestFilePath(kIhfoV1CrxFileName), staged_v1));
    base::test::TestFuture<base::expected<base::FilePath, UnpackerError>>
        put_future;
    cache->Put(staged_v1, kIhfoAppId, kIhfoV2CrxHash, put_future.GetCallback());
    ASSERT_TRUE(put_future.Take().has_value());
  }

  auto installer = base::MakeRefCounted<TestInstaller>();
  const CategorizedError error = RunIhfoPipelines(
      cache, installer,
      {
          {
              .pipeline_id = "first",
              .operations =
                  {
                      {.type = "download",
                       .sha256_out = kIhfoV2CrxHash,
                       .size = kIhfoV2CrxSize,
                       .urls = {first_url}},
                      {.type = "crx3", .sha256_in = kIhfoV2CrxHash},
                  },
          },
          {
              .pipeline_id = "full",
              .operations =
                  {
                      {.type = "download",
                       .sha256_out = kIhfoV2CrxHash,
                       .size = kIhfoV2CrxSize,
                       .urls = {full_url}},
                      {.type = "crx3", .sha256_in = kIhfoV2CrxHash},
                  },
          },
      });

  EXPECT_EQ(error.category, ErrorCategory::kNone);
  EXPECT_EQ(installer->install_count(), 1);
  // First pipeline hit the poisoned cache entry (no download) and evicted it;
  // fallback pipeline missed cache and downloaded `full_url`.
  ASSERT_EQ(downloaded_urls_.size(), 1u);
  EXPECT_EQ(downloaded_urls_[0], full_url);

  const auto cached = GetFromCache(cache, kIhfoV2CrxHash);
  ASSERT_TRUE(cached.has_value());
  EXPECT_TRUE(
      base::ContentsEqual(GetTestFilePath(kIhfoV2CrxFileName), cached.value()));
}

TEST_F(PipelineTest, ForwardsAllowUpdatesOnMeteredConnection) {
  for (const auto& [is_foreground, allow_metered] :
       {std::pair{true, false}, std::pair{false, true}}) {
    auto downloader = base::MakeRefCounted<RecordingDownloader>();
    std::optional<bool> recorded_allow_metered;
    config_->SetCrxDownloaderFactory(
        base::MakeRefCounted<RecordingDownloaderFactory>(
            downloader, base::BindLambdaForTesting([&](bool allow) {
              recorded_allow_metered = allow;
            })));

    const ProtocolParser::App app = {
        .status = "ok",
        .pipelines = {{
            .pipeline_id = "p1",
            .operations =
                {
                    {.type = "download",
                     .sha256_out = kDummyPayloadSha256,
                     .size = 10,
                     .urls = {GURL("http://localhost/download/file.crx")}},
                    {.type = "crx3", .sha256_in = kDummyPayloadSha256},
                },
        }},
    };

    auto start_callback =
        BuildPipeline(config_, base::MakeRefCounted<CrxCache>(std::nullopt),
                      app, is_foreground, allow_metered);
    ASSERT_TRUE(start_callback.has_value());

    base::test::TestFuture<CategorizedError> done;
    CancelCallback cancel =
        std::move(*start_callback)
            .Run(done.GetCallback<const CategorizedError&>());
    ASSERT_TRUE(base::test::RunUntil([&] { return downloader->started(); }));
    EXPECT_EQ(recorded_allow_metered, allow_metered);
    std::move(cancel).Run(CancelMode::kKeepPartialDownload);
    ASSERT_TRUE(done.Wait());
  }
}

TEST_F(PipelineTest, DownloaderInitiatedCancelSkipsFallback) {
  static constexpr int kCostBlockedError = static_cast<int>(0x80200059);
  const GURL first_url("http://localhost/download/delta.crx");
  const GURL fallback_url("http://localhost/download/full.crx");
  config_->SetCrxDownloaderFactory(
      base::MakeRefCounted<SelfCancellingDownloaderFactory>(
          kCostBlockedError, base::BindLambdaForTesting([&](const GURL& url) {
            downloaded_urls_.push_back(url);
          })));

  const ProtocolParser::App app = {
      .status = "ok",
      .pipelines =
          {
              {
                  .pipeline_id = "delta",
                  .operations =
                      {
                          {.type = "download",
                           .sha256_out = kDummyPayloadSha256,
                           .size = 10,
                           .urls = {first_url}},
                          {.type = "crx3", .sha256_in = kDummyPayloadSha256},
                      },
              },
              {
                  .pipeline_id = "full",
                  .operations =
                      {
                          {.type = "download",
                           .sha256_out = kDummyPayloadSha256,
                           .size = 10,
                           .urls = {fallback_url}},
                          {.type = "crx3", .sha256_in = kDummyPayloadSha256},
                      },
              },
          },
  };

  auto start_callback = BuildPipeline(
      config_, base::MakeRefCounted<CrxCache>(std::nullopt), app,
      /*is_foreground=*/false, /*allow_updates_on_metered_connection=*/false);
  ASSERT_TRUE(start_callback.has_value());

  base::test::TestFuture<CategorizedError> done;
  CancelCallback cancel = std::move(*start_callback)
                              .Run(done.GetCallback<const CategorizedError&>());
  const CategorizedError error = done.Get();
  EXPECT_EQ(error.category, ErrorCategory::kDownload);
  EXPECT_EQ(error.code, std::to_underlying(CrxDownloaderError::CANCELLED));
  EXPECT_EQ(error.extra, kCostBlockedError);
  EXPECT_EQ(downloaded_urls_, std::vector<GURL>{first_url});
}

// Verifies that switching to a metered connection while the space check runs
// fails `DownloadOperation()` with `UPDATE_DISABLED` and skips fallback.
TEST_F(PipelineTest,
       MeteredTransitionDuringSpaceCheckBlocksDownloadWithoutFallback) {
  const GURL delta_url("http://localhost/download/delta.crx");
  const GURL full_url("http://localhost/download/full.crx");
  config_->SetCrxDownloaderFactory(
      base::MakeRefCounted<FileServingDownloaderFactory>(
          temp_dir_.GetPath(),
          base::flat_map<GURL, std::string>{
              {delta_url, kIhfoV1CrxFileName},
              {full_url, kIhfoV2CrxFileName},
          },
          base::BindLambdaForTesting(
              [this](const GURL& url) { downloaded_urls_.push_back(url); })));

  const ProtocolParser::App app = {
      .status = "ok",
      .pipelines =
          {
              {
                  .pipeline_id = "delta",
                  .operations =
                      {
                          {.type = "download",
                           .sha256_out = kDummyPayloadSha256,
                           .size = 10,
                           .urls = {delta_url}},
                          {.type = "crx3", .sha256_in = kDummyPayloadSha256},
                      },
              },
              {
                  .pipeline_id = "full",
                  .operations =
                      {
                          {.type = "download",
                           .sha256_out = kDummyPayloadSha256,
                           .size = 10,
                           .urls = {full_url}},
                          {.type = "crx3", .sha256_in = kDummyPayloadSha256},
                      },
              },
          },
  };

  std::atomic<int> space_check_calls = 0;
  base::RunLoop space_check_started_loop;
  base::RepeatingClosure quit_space_check_loop =
      space_check_started_loop.QuitClosure();
  scoped_refptr<base::SequencedTaskRunner> main_task_runner =
      base::SequencedTaskRunner::GetCurrentDefault();
  base::TestWaitableEvent release_space_check;

  base::test::TestFuture<
      base::expected<PipelineStartCallback, CategorizedError>>
      pipeline_future;
  MakePipeline(
      config_,
      base::BindLambdaForTesting([&](const base::FilePath&) -> int64_t {
        ++space_check_calls;
        main_task_runner->PostTask(FROM_HERE, quit_space_check_loop);
        release_space_check.Wait();
        return 100'000;
      }),
      /*is_foreground=*/false, /*allow_updates_on_metered_connection=*/false,
      "session_id", base::MakeRefCounted<CrxCache>(std::nullopt),
      crx_file::VerifierFormat::CRX3, kIhfoAppId, base::ToVector(ihfo_hash),
      /*install_data_index=*/"",
      base::MakeRefCounted<ReadOnlyTestInstaller>(temp_dir_.GetPath()),
      base::DoNothing(), base::DoNothing(), base::DoNothing(),
      base::DoNothing(), base::DoNothing(), action_handler_, app,
      pipeline_future.GetCallback());
  auto start_callback = pipeline_future.Take();
  ASSERT_TRUE(start_callback.has_value());

  base::test::TestFuture<CategorizedError> done;
  CancelCallback cancel = std::move(*start_callback)
                              .Run(done.GetCallback<const CategorizedError&>());
  // Pause the ThreadPool space check so the connection can become metered
  // before `DownloadOperation()` starts, then release it.
  space_check_started_loop.Run();
  config_->SetIsNetworkConnectionMetered(true);
  release_space_check.Signal();

  const CategorizedError error = done.Get();
  EXPECT_EQ(error.category, ErrorCategory::kService);
  EXPECT_EQ(error.code, std::to_underlying(ServiceError::UPDATE_DISABLED));
  EXPECT_TRUE(downloaded_urls_.empty());
  // Only the primary pipeline ran its space check; the fallback was skipped.
  EXPECT_EQ(space_check_calls.load(), 1);
}

// Verifies that switching to a metered connection during delta patching blocks
// the full-download fallback pipeline with `UPDATE_DISABLED`.
TEST_F(PipelineTest,
       MeteredTransitionDuringDeltaPatchFallbackBlocksFullDownload) {
  const GURL delta_url("http://localhost/download/delta.crx");
  const GURL full_url("http://localhost/download/full.crx");
  config_->SetCrxDownloaderFactory(
      base::MakeRefCounted<FileServingDownloaderFactory>(
          temp_dir_.GetPath(),
          base::flat_map<GURL, std::string>{
              {delta_url, kIhfoV1CrxFileName},
              {full_url, kIhfoV2CrxFileName},
          },
          base::BindLambdaForTesting(
              [this](const GURL& url) { downloaded_urls_.push_back(url); })));

  const ProtocolParser::App app = {
      .status = "ok",
      .pipelines =
          {
              {
                  .pipeline_id = "delta",
                  .operations =
                      {
                          {.type = "download",
                           .sha256_out = kIhfoV1CrxHash,
                           .size = kIhfoV1CrxSize,
                           .urls = {delta_url}},
                          {.type = "puff",
                           .sha256_out = kIhfoV2CrxHash,
                           .sha256_previous = kIhfoV1CrxHash},
                          {.type = "crx3", .sha256_in = kIhfoV2CrxHash},
                      },
              },
              {
                  .pipeline_id = "full",
                  .operations =
                      {
                          {.type = "download",
                           .sha256_out = kIhfoV2CrxHash,
                           .size = kIhfoV2CrxSize,
                           .urls = {full_url}},
                          {.type = "crx3", .sha256_in = kIhfoV2CrxHash},
                      },
              },
          },
  };

  base::test::TestFuture<
      base::expected<PipelineStartCallback, CategorizedError>>
      pipeline_future;
  MakePipeline(
      config_, base::BindRepeating([](const base::FilePath&) -> int64_t {
        return 1 << 20;
      }),
      /*is_foreground=*/false, /*allow_updates_on_metered_connection=*/false,
      "session_id", base::MakeRefCounted<CrxCache>(std::nullopt),
      crx_file::VerifierFormat::CRX3, kIhfoAppId, base::ToVector(ihfo_hash),
      /*install_data_index=*/"",
      base::MakeRefCounted<ReadOnlyTestInstaller>(temp_dir_.GetPath()),
      base::BindLambdaForTesting([this](ComponentState state) {
        // Flip to metered when delta patching starts; `puff` then fails
        // because `CrxCache` is unavailable and falls back to `full`.
        if (state == ComponentState::kPatching) {
          config_->SetIsNetworkConnectionMetered(true);
        }
      }),
      base::DoNothing(), base::DoNothing(), base::DoNothing(),
      base::DoNothing(), action_handler_, app, pipeline_future.GetCallback());
  auto start_callback = pipeline_future.Take();
  ASSERT_TRUE(start_callback.has_value());

  base::test::TestFuture<CategorizedError> done;
  CancelCallback cancel = std::move(*start_callback)
                              .Run(done.GetCallback<const CategorizedError&>());
  const CategorizedError error = done.Get();
  EXPECT_EQ(error.category, ErrorCategory::kService);
  EXPECT_EQ(error.code, std::to_underlying(ServiceError::UPDATE_DISABLED));
  // Only the delta payload was downloaded; the full fallback was blocked.
  EXPECT_EQ(downloaded_urls_, std::vector<GURL>{delta_url});
}

}  // namespace update_client
