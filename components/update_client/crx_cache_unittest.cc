// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/update_client/crx_cache.h"

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/files/file.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/json/json_reader.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/synchronization/waitable_event.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/bind.h"
#include "base/test/task_environment.h"
#include "base/types/expected.h"
#include "base/values.h"
#include "components/update_client/test_utils.h"
#include "components/update_client/update_client_errors.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace update_client {
namespace {

auto ExpectPathExists() {
  return base::BindOnce(
      [](base::expected<base::FilePath, UnpackerError> result) {
        ASSERT_TRUE(result.has_value()) << std::to_underlying(result.error());
        EXPECT_TRUE(base::PathExists(result.value())) << result.value().value();
      });
}

auto ExpectError(UnpackerError error) {
  return base::BindOnce(
      [](UnpackerError error,
         base::expected<base::FilePath, UnpackerError> result) {
        ASSERT_FALSE(result.has_value()) << result.value();
        EXPECT_EQ(result.error(), error);
      },
      error);
}

auto ExpectHashes(
    const std::multimap<std::string, std::string>& expected_hashes) {
  return base::BindOnce(
      [](const std::multimap<std::string, std::string>& expected_hashes,
         const std::multimap<std::string, std::string>& result) {
        EXPECT_EQ(result, expected_hashes);
      },
      expected_hashes);
}

// Returns the app ID that the `metadata.json` persisted in `cache_dir` records
// for `hash`, or `std::nullopt` if the file has no entry for `hash`. Adds a
// test failure if the file is missing or is not a JSON dictionary.
std::optional<std::string> PersistedAppId(const base::FilePath& cache_dir,
                                          const std::string& hash) {
  std::string json;
  if (!base::ReadFileToString(
          cache_dir.Append(FILE_PATH_LITERAL("metadata.json")), &json)) {
    ADD_FAILURE() << "No metadata.json in " << cache_dir;
    return std::nullopt;
  }
  const std::optional<base::DictValue> metadata =
      base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC);
  if (!metadata) {
    ADD_FAILURE() << "metadata.json is not a JSON dictionary: " << json;
    return std::nullopt;
  }
  const base::DictValue* hashes = metadata->FindDict("hashes");
  const base::DictValue* entry = hashes ? hashes->FindDict(hash) : nullptr;
  const std::optional<std::string_view> app_id =
      entry ? entry->FindStr("appid") : std::nullopt;
  return app_id ? std::make_optional<std::string>(*app_id) : std::nullopt;
}

}  // namespace

class CrxCacheTest : public testing::Test {
 protected:
  void SetUp() override { ASSERT_TRUE(temp_dir_.CreateUniqueTempDir()); }

  base::FilePath TempPath(const std::string& basename) {
    return temp_dir_.GetPath().AppendUTF8(basename);
  }

  base::FilePath MakeFile() {
    base::FilePath out;
    EXPECT_TRUE(base::CreateTemporaryFileInDir(temp_dir_.GetPath(), &out));
    return out;
  }

  void RunLoop() {
    loop_->Run();
    loop_ = std::make_unique<base::RunLoop>();
  }

  base::RepeatingClosure Quit() { return loop_->QuitClosure(); }

 private:
  base::ScopedTempDir temp_dir_;
  base::test::TaskEnvironment env_;
  std::unique_ptr<base::RunLoop> loop_ = std::make_unique<base::RunLoop>();
};

TEST_F(CrxCacheTest, PutGet) {
  scoped_refptr<CrxCache> cache =
      base::MakeRefCounted<CrxCache>(TempPath("cache_dir"));
  cache->Put(MakeFile(), "appid", "hash", ExpectPathExists());
  cache->GetByHash("hash", ExpectPathExists().Then(Quit()));
  RunLoop();
}

TEST_F(CrxCacheTest, GetMissing) {
  scoped_refptr<CrxCache> cache =
      base::MakeRefCounted<CrxCache>(TempPath("cache_dir"));
  cache->Put(MakeFile(), "appid", "hash", ExpectPathExists());
  cache->GetByHash(
      "hash2", ExpectError(UnpackerError::kCrxCacheFileNotCached).Then(Quit()));
  RunLoop();
}

TEST_F(CrxCacheTest, PutReplacesByAppId) {
  scoped_refptr<CrxCache> cache =
      base::MakeRefCounted<CrxCache>(TempPath("cache_dir"));
  cache->Put(MakeFile(), "appid", "hash", ExpectPathExists());
  cache->GetByHash("hash", ExpectPathExists().Then(Quit()));
  RunLoop();
  cache->Put(MakeFile(), "appid", "hash2", ExpectPathExists());
  cache->GetByHash("hash", ExpectError(UnpackerError::kCrxCacheFileNotCached));
  cache->GetByHash("hash2", ExpectPathExists().Then(Quit()));
  RunLoop();
}

TEST_F(CrxCacheTest, PutAlreadyCached) {
  scoped_refptr<CrxCache> cache =
      base::MakeRefCounted<CrxCache>(TempPath("cache_dir"));
  cache->Put(MakeFile(), "appid", "hash", ExpectPathExists());
  cache->GetByHash(
      "hash",
      base::BindLambdaForTesting(
          [&](base::expected<base::FilePath, UnpackerError> result) {
            if (!result.has_value()) {
              Quit().Run();
            }
            ASSERT_TRUE(result.has_value())
                << std::to_underlying(result.error());
            cache->Put(
                result.value(), "appid", "hash",
                base::BindLambdaForTesting(
                    [&](base::expected<base::FilePath, UnpackerError> result2) {
                      if (!result2.has_value()) {
                        Quit().Run();
                      }
                      ASSERT_TRUE(result2.has_value())
                          << std::to_underlying(result2.error());
                      cache->GetByHash("hash", ExpectPathExists().Then(Quit()));
                    }));
          }));
  RunLoop();
}

TEST_F(CrxCacheTest, CacheNotProvided) {
  scoped_refptr<CrxCache> cache = base::MakeRefCounted<CrxCache>(std::nullopt);
  cache->Put(base::FilePath(FILE_PATH_LITERAL("crxcache_test_file")), "appid",
             "hash", ExpectError(UnpackerError::kCrxCacheNotProvided));
  cache->GetByHash("hash", ExpectError(UnpackerError::kCrxCacheNotProvided));
  cache->RemoveAll("appid", base::DoNothing());
  cache->ListHashesByAppId(ExpectHashes({}).Then(Quit()));
  RunLoop();
}

TEST_F(CrxCacheTest, ListHashesByAppId) {
  scoped_refptr<CrxCache> cache =
      base::MakeRefCounted<CrxCache>(TempPath("cache_dir"));
  cache->ListHashesByAppId(ExpectHashes({}));
  cache->Put(MakeFile(), "appid", "hash", ExpectPathExists());
  cache->ListHashesByAppId(ExpectHashes({{"appid", "hash"}}));
  cache->Put(MakeFile(), "appid2", "hash2", ExpectPathExists());
  cache->ListHashesByAppId(
      ExpectHashes({{"appid", "hash"}, {"appid2", "hash2"}}).Then(Quit()));
  RunLoop();
  cache->Put(MakeFile(), "appid", "hash3", ExpectPathExists());
  cache->ListHashesByAppId(
      ExpectHashes({{"appid", "hash3"}, {"appid2", "hash2"}}).Then(Quit()));
  RunLoop();
}

TEST_F(CrxCacheTest, RemoveAll) {
  scoped_refptr<CrxCache> cache =
      base::MakeRefCounted<CrxCache>(TempPath("cache_dir"));
  cache->Put(MakeFile(), "appid", "hash", ExpectPathExists());
  cache->Put(MakeFile(), "appid2", "hash2", ExpectPathExists());
  cache->ListHashesByAppId(
      ExpectHashes({{"appid", "hash"}, {"appid2", "hash2"}}).Then(Quit()));
  RunLoop();
  cache->RemoveAll("appid", base::DoNothing());
  cache->ListHashesByAppId(ExpectHashes({{"appid2", "hash2"}}).Then(Quit()));
  RunLoop();
  cache->RemoveAll("appid2", base::DoNothing());
  cache->ListHashesByAppId(ExpectHashes({}).Then(Quit()));
  RunLoop();
}

TEST_F(CrxCacheTest, RemoveIfNot) {
  scoped_refptr<CrxCache> cache =
      base::MakeRefCounted<CrxCache>(TempPath("cache_dir"));
  cache->Put(MakeFile(), "appid", "hash", ExpectPathExists());
  cache->Put(MakeFile(), "appid2", "hash2", ExpectPathExists());
  cache->Put(MakeFile(), "appid3", "hash3", ExpectPathExists());
  cache->ListHashesByAppId(
      ExpectHashes(
          {{"appid", "hash"}, {"appid2", "hash2"}, {"appid3", "hash3"}})
          .Then(Quit()));
  RunLoop();
  cache->RemoveIfNot({"appid2", "appid4"}, base::DoNothing());
  cache->GetByHash("hash", ExpectError(UnpackerError::kCrxCacheFileNotCached));
  cache->GetByHash("hash2", ExpectPathExists());
  cache->GetByHash("hash3", ExpectError(UnpackerError::kCrxCacheFileNotCached));
  cache->ListHashesByAppId(ExpectHashes({{"appid2", "hash2"}}).Then(Quit()));
  RunLoop();
}

// `Put()`, `RemoveAll()`, and `RemoveIfNot()` persist `metadata.json`
// synchronously on the cache sequence before invoking their callbacks, so the
// new metadata is already on disk as soon as the callback runs.
TEST_F(CrxCacheTest, PutCommitsMetadataImmediately) {
  const base::FilePath cache_dir = TempPath("cache_dir");
  scoped_refptr<CrxCache> cache = base::MakeRefCounted<CrxCache>(cache_dir);
  cache->Put(MakeFile(), "appid", "hash", ExpectPathExists().Then(Quit()));
  RunLoop();

  EXPECT_EQ(PersistedAppId(cache_dir, "hash"), "appid");
}

TEST_F(CrxCacheTest, FailedPutCommitsEvictionImmediately) {
  const base::FilePath cache_dir = TempPath("cache_dir");
  scoped_refptr<CrxCache> cache = base::MakeRefCounted<CrxCache>(cache_dir);
  cache->Put(MakeFile(), "appid", "hash", ExpectPathExists().Then(Quit()));
  RunLoop();
  ASSERT_EQ(PersistedAppId(cache_dir, "hash"), "appid");

  // `Put()` evicts the entries of the app before it moves the new file into
  // the cache. The move fails because the file does not exist.
  cache->Put(TempPath("missing_file"), "appid", "hash2",
             ExpectError(UnpackerError::kFailedToAddToCache).Then(Quit()));
  RunLoop();

  EXPECT_EQ(PersistedAppId(cache_dir, "hash"), std::nullopt);
  EXPECT_EQ(PersistedAppId(cache_dir, "hash2"), std::nullopt);
}

TEST_F(CrxCacheTest, RemoveAllCommitsMetadataImmediately) {
  const base::FilePath cache_dir = TempPath("cache_dir");
  scoped_refptr<CrxCache> cache = base::MakeRefCounted<CrxCache>(cache_dir);
  cache->Put(MakeFile(), "appid", "hash", ExpectPathExists());
  cache->Put(MakeFile(), "appid2", "hash2", ExpectPathExists().Then(Quit()));
  RunLoop();
  ASSERT_EQ(PersistedAppId(cache_dir, "hash"), "appid");
  ASSERT_EQ(PersistedAppId(cache_dir, "hash2"), "appid2");

  cache->RemoveAll("appid", Quit());
  RunLoop();

  EXPECT_EQ(PersistedAppId(cache_dir, "hash"), std::nullopt);
  EXPECT_EQ(PersistedAppId(cache_dir, "hash2"), "appid2");
}

TEST_F(CrxCacheTest, RemoveIfNotCommitsMetadataImmediately) {
  const base::FilePath cache_dir = TempPath("cache_dir");
  scoped_refptr<CrxCache> cache = base::MakeRefCounted<CrxCache>(cache_dir);
  cache->Put(MakeFile(), "appid", "hash", ExpectPathExists());
  cache->Put(MakeFile(), "appid2", "hash2", ExpectPathExists().Then(Quit()));
  RunLoop();
  ASSERT_EQ(PersistedAppId(cache_dir, "hash"), "appid");
  ASSERT_EQ(PersistedAppId(cache_dir, "hash2"), "appid2");

  cache->RemoveIfNot({"appid2"}, Quit());
  RunLoop();

  EXPECT_EQ(PersistedAppId(cache_dir, "hash"), std::nullopt);
  EXPECT_EQ(PersistedAppId(cache_dir, "hash2"), "appid2");
}

TEST_F(CrxCacheTest, FlushPersistsMetadataForSubsequentCache) {
  const base::FilePath cache_dir = TempPath("cache_dir");
  {
    scoped_refptr<CrxCache> cache = base::MakeRefCounted<CrxCache>(cache_dir);
    cache->Put(MakeFile(), "appid", "hash", base::DoNothing());
    cache->Flush(Quit());
    RunLoop();

    // `metadata.json` must already be on disk before `cache` is destroyed.
    EXPECT_EQ(PersistedAppId(cache_dir, "hash"), "appid");
  }

  // A new `CrxCache` on the same directory must see the persisted entry and
  // retain the cached CRX file rather than deleting it as an orphan.
  scoped_refptr<CrxCache> cache2 = base::MakeRefCounted<CrxCache>(cache_dir);
  cache2->GetByHash("hash", ExpectPathExists().Then(Quit()));
  RunLoop();
}

TEST_F(CrxCacheTest, FlushPersistsEviction) {
  const base::FilePath cache_dir = TempPath("cache_dir");
  {
    scoped_refptr<CrxCache> cache = base::MakeRefCounted<CrxCache>(cache_dir);
    cache->Put(MakeFile(), "appid", "hash", base::DoNothing());
    cache->Flush(Quit());
    RunLoop();
    ASSERT_EQ(PersistedAppId(cache_dir, "hash"), "appid");

    cache->RemoveAll("appid", base::DoNothing());
    cache->Flush(Quit());
    RunLoop();

    // Check `metadata.json` itself: a new `CrxCache` drops the entry of a
    // missing file whether or not the eviction was persisted.
    EXPECT_EQ(PersistedAppId(cache_dir, "hash"), std::nullopt);
  }

  scoped_refptr<CrxCache> cache2 = base::MakeRefCounted<CrxCache>(cache_dir);
  cache2->GetByHash(
      "hash", ExpectError(UnpackerError::kCrxCacheFileNotCached).Then(Quit()));
  RunLoop();
}

TEST_F(CrxCacheTest, FlushSynchronousDoneCallbackDoesNotPumpCurrentSequence) {
  const base::FilePath cache_dir = TempPath("cache_dir");
  scoped_refptr<CrxCache> cache = base::MakeRefCounted<CrxCache>(cache_dir);

  bool queued_task_ran = false;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindLambdaForTesting([&] { queued_task_ran = true; }));

  cache->Put(MakeFile(), "appid", "hash", base::DoNothing());
  base::WaitableEvent flushed;
  cache->Flush(
      /*reply_callback=*/{},
      /*synchronous_done_callback=*/base::BindOnce(&base::WaitableEvent::Signal,
                                                   base::Unretained(&flushed)));
  flushed.Wait();

  EXPECT_EQ(PersistedAppId(cache_dir, "hash"), "appid");
  EXPECT_FALSE(queued_task_ran);
}

TEST_F(CrxCacheTest, FlushCacheNotProvided) {
  scoped_refptr<CrxCache> cache = base::MakeRefCounted<CrxCache>(std::nullopt);
  bool synchronous_done = false;
  cache->Flush(Quit(),
               base::BindLambdaForTesting([&] { synchronous_done = true; }));
  RunLoop();
  EXPECT_TRUE(synchronous_done);
}

TEST_F(CrxCacheTest, StartupReconcilesStaleMetadataAndOrphans) {
  const base::FilePath cache_dir = TempPath("cache_dir");
  {
    scoped_refptr<CrxCache> cache = base::MakeRefCounted<CrxCache>(cache_dir);
    cache->Put(MakeFile(), "appid", "hash", base::DoNothing());
    cache->Put(MakeFile(), "appid2", "hash2", base::DoNothing());
    cache->Flush(Quit());
    RunLoop();
  }

  // Delete `hash` on disk and plant an orphan file not in `metadata.json`.
  ASSERT_TRUE(base::DeleteFile(cache_dir.AppendASCII("hash")));
  const base::FilePath orphan_file = cache_dir.AppendASCII("orphan");
  ASSERT_TRUE(base::WriteFile(orphan_file, "orphan"));

  scoped_refptr<CrxCache> cache2 = base::MakeRefCounted<CrxCache>(cache_dir);
  cache2->Flush(Quit());
  RunLoop();

  EXPECT_FALSE(base::PathExists(orphan_file));
  EXPECT_TRUE(base::PathExists(cache_dir.AppendASCII("hash2")));
  EXPECT_EQ(PersistedAppId(cache_dir, "hash"), std::nullopt);
  EXPECT_EQ(PersistedAppId(cache_dir, "hash2"), "appid2");
}

TEST_F(CrxCacheTest, StartupRestoresMissingMetadataFromTempFile) {
  const base::FilePath cache_dir = TempPath("cache_dir");
  ASSERT_TRUE(base::CreateDirectory(cache_dir));
  const base::FilePath cached_file = cache_dir.AppendASCII("hash");
  ASSERT_TRUE(base::WriteFile(cached_file, "payload"));

  base::FilePath temp_metadata_path;
  base::File temp_file = base::CreateAndOpenTemporaryFileInDir(
      cache_dir, &temp_metadata_path, /*additional_flags=*/0,
      FILE_PATH_LITERAL("metadata.json"));
  ASSERT_TRUE(temp_file.IsValid());
  temp_file.Close();
  ASSERT_TRUE(base::WriteFile(temp_metadata_path,
                              R"({"hashes":{"hash":{"appid":"appid"}}})"));

  scoped_refptr<CrxCache> cache = base::MakeRefCounted<CrxCache>(cache_dir);
  cache->GetByHash("hash", ExpectPathExists().Then(Quit()));
  RunLoop();

  EXPECT_TRUE(base::PathExists(cached_file));
  EXPECT_EQ(PersistedAppId(cache_dir, "hash"), "appid");
}

}  // namespace update_client
