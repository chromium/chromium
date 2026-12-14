// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/update_client/crx_cache.h"

#include <stddef.h>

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
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/json/json_reader.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/synchronization/waitable_event.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/bind.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/types/expected.h"
#include "base/values.h"
#include "build/build_config.h"
#include "components/update_client/test_utils.h"
#include "components/update_client/update_client_errors.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace update_client {
namespace {

constexpr size_t kSha256HexLength = 64;
constexpr char kEmptyFileSha256[] =
    "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855";
static_assert(std::string_view(kEmptyFileSha256).size() == kSha256HexLength);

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

  void Discard(scoped_refptr<CrxCache> cache, const base::FilePath& file) {
    base::test::TestFuture<void> future;
    cache->Discard(file, future.GetCallback());
    EXPECT_TRUE(future.Wait());
  }

  void ExpectDiscardExternalPaths(scoped_refptr<CrxCache> cache) {
    base::ScopedTempDir external_dir;
    ASSERT_TRUE(external_dir.CreateUniqueTempDirUnderPath(temp_dir_.GetPath()));
    const base::FilePath root = external_dir.GetPath();

    // Empty and relative paths are ignored (no-crash smoke checks, avoiding
    // `SetCurrentDirectory()` in a multi-threaded `TaskEnvironment` test).
    {
      SCOPED_TRACE("empty and relative paths");
      Discard(cache, base::FilePath());
      Discard(cache, base::FilePath(FILE_PATH_LITERAL("relative_file")));
    }

    // An empty external directory is left alone.
    {
      SCOPED_TRACE("existing empty directory");
      const base::FilePath empty_dir =
          root.Append(FILE_PATH_LITERAL("empty_dir"));
      ASSERT_TRUE(base::CreateDirectory(empty_dir));
      Discard(cache, empty_dir);
      EXPECT_TRUE(base::DirectoryExists(empty_dir));
    }

    // A missing path ending in a separator leaves its empty parent directory
    // intact.
    {
      SCOPED_TRACE("missing path with trailing separator");
      const base::FilePath trailing_sep_parent =
          root.Append(FILE_PATH_LITERAL("trailing_sep_parent"));
      ASSERT_TRUE(base::CreateDirectory(trailing_sep_parent));
      Discard(cache, trailing_sep_parent.Append(FILE_PATH_LITERAL("missing"))
                         .AsEndingWithSeparator());
      EXPECT_TRUE(base::DirectoryExists(trailing_sep_parent));
    }

    // A missing file path without a trailing separator removes its empty parent
    // directory.
    {
      SCOPED_TRACE("missing file removes empty parent directory");
      const base::FilePath missing_file_parent =
          root.Append(FILE_PATH_LITERAL("missing_file_parent"));
      ASSERT_TRUE(base::CreateDirectory(missing_file_parent));
      Discard(cache, missing_file_parent.Append(FILE_PATH_LITERAL("missing")));
      EXPECT_FALSE(base::DirectoryExists(missing_file_parent));
    }

    // Paths referencing a parent directory (`..`) fail closed and are left
    // alone.
    {
      SCOPED_TRACE("path referencing parent directory");
      const base::FilePath sub_dir = root.Append(FILE_PATH_LITERAL("sub_dir"));
      ASSERT_TRUE(base::CreateDirectory(sub_dir));
      const base::FilePath outside_file =
          root.Append(FILE_PATH_LITERAL("outside_file"));
      ASSERT_TRUE(base::WriteFile(outside_file, "keep"));
      Discard(cache, sub_dir.Append(FILE_PATH_LITERAL(".."))
                         .Append(FILE_PATH_LITERAL("outside_file")));
      EXPECT_TRUE(base::PathExists(outside_file));
    }

    // An external file and its empty parent directory are deleted.
    {
      SCOPED_TRACE("external file and empty parent directory");
      const base::FilePath download_dir =
          root.Append(FILE_PATH_LITERAL("download_dir"));
      ASSERT_TRUE(base::CreateDirectory(download_dir));
      const base::FilePath download_file =
          download_dir.Append(FILE_PATH_LITERAL("crx"));
      ASSERT_TRUE(base::WriteFile(download_file, "data"));
      Discard(cache, download_file);
      EXPECT_FALSE(base::PathExists(download_file));
      EXPECT_FALSE(base::DirectoryExists(download_dir));
    }

    // A non-empty parent directory is preserved when a sibling remains.
    {
      SCOPED_TRACE("non-empty parent directory with sibling");
      const base::FilePath shared_dir =
          root.Append(FILE_PATH_LITERAL("shared_dir"));
      ASSERT_TRUE(base::CreateDirectory(shared_dir));
      const base::FilePath target_file =
          shared_dir.Append(FILE_PATH_LITERAL("target"));
      const base::FilePath sibling_file =
          shared_dir.Append(FILE_PATH_LITERAL("sibling"));
      ASSERT_TRUE(base::WriteFile(target_file, "target"));
      ASSERT_TRUE(base::WriteFile(sibling_file, "sibling"));
      Discard(cache, target_file);
      EXPECT_FALSE(base::PathExists(target_file));
      EXPECT_TRUE(base::PathExists(sibling_file));
      EXPECT_TRUE(base::DirectoryExists(shared_dir));
    }
  }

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
  ExpectDiscardExternalPaths(cache);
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

TEST_F(CrxCacheTest, DiscardExternalPaths) {
  const base::FilePath cache_dir = TempPath("cache_dir");
  scoped_refptr<CrxCache> cache = base::MakeRefCounted<CrxCache>(cache_dir);
  cache->Put(MakeFile(), "appid", "hash", ExpectPathExists());
  cache->Put(MakeFile(), "appid2", kEmptyFileSha256,
             ExpectPathExists().Then(Quit()));
  RunLoop();

  ExpectDiscardExternalPaths(cache);

  cache->ListHashesByAppId(
      ExpectHashes({{"appid", "hash"}, {"appid2", kEmptyFileSha256}})
          .Then(Quit()));
  RunLoop();
}

TEST_F(CrxCacheTest, DiscardCacheOwnership) {
  const base::FilePath cache_dir = TempPath("cache_dir");
  scoped_refptr<CrxCache> cache = base::MakeRefCounted<CrxCache>(cache_dir);
  cache->Put(MakeFile(), "appid", "hash", ExpectPathExists());
  cache->Put(MakeFile(), "appid2", kEmptyFileSha256,
             ExpectPathExists().Then(Quit()));
  RunLoop();

  // An existing empty cache directory (with or without a trailing separator)
  // is left alone.
  {
    SCOPED_TRACE("empty cache directory");
    const base::FilePath empty_cache_dir = TempPath("empty_cache_dir");
    scoped_refptr<CrxCache> empty_cache =
        base::MakeRefCounted<CrxCache>(empty_cache_dir);
    Discard(empty_cache, empty_cache_dir);
    Discard(empty_cache, empty_cache_dir.AsEndingWithSeparator());
    EXPECT_TRUE(base::DirectoryExists(empty_cache_dir));
  }

  // Populated `cache_dir` (with or without a trailing separator) is left alone.
  {
    SCOPED_TRACE("populated cache directory");
    Discard(cache, cache_dir);
    Discard(cache, cache_dir.AsEndingWithSeparator());
    EXPECT_TRUE(base::DirectoryExists(cache_dir));
  }

  // If the cache directory is missing from disk, discarding its path still
  // leaves the empty parent directory alone.
  {
    SCOPED_TRACE("missing cache directory");
    const base::FilePath missing_cache_parent =
        TempPath("missing_cache_parent");
    ASSERT_TRUE(base::CreateDirectory(missing_cache_parent));
    const base::FilePath missing_cache_dir =
        missing_cache_parent.Append(FILE_PATH_LITERAL("cache_dir"));
    scoped_refptr<CrxCache> missing_cache =
        base::MakeRefCounted<CrxCache>(missing_cache_dir);
    missing_cache->Flush(Quit());
    RunLoop();
    ASSERT_TRUE(base::DeleteFile(missing_cache_dir));
    Discard(missing_cache, missing_cache_dir);
    EXPECT_TRUE(base::DirectoryExists(missing_cache_parent));
  }

  // An orphaned file inside `cache_dir` is left alone.
  {
    SCOPED_TRACE("orphaned file in cache directory");
    const base::FilePath orphan_file =
        cache_dir.Append(FILE_PATH_LITERAL("orphan"));
    ASSERT_TRUE(base::WriteFile(orphan_file, "orphan"));
    Discard(cache, orphan_file);
    EXPECT_TRUE(base::PathExists(orphan_file));
  }

  // A trailing separator on a valid cached file leaves the file and entry
  // intact.
  {
    SCOPED_TRACE("trailing separator on cached file");
    Discard(cache,
            cache_dir.AppendUTF8(kEmptyFileSha256).AsEndingWithSeparator());
  }

  // Non-ASCII and non-UTF-8 basenames inside `cache_dir` do not crash and
  // leave cached entries intact.
  {
    SCOPED_TRACE("non-ASCII and non-UTF-8 basenames in cache directory");
    Discard(cache, cache_dir.AppendUTF8("\xc3\xa9"));
#if BUILDFLAG(IS_POSIX)
    Discard(cache, cache_dir.Append(FILE_PATH_LITERAL("\xff")));
#endif
  }

  // A non-64-hex key skips eviction and stays in the cache.
  {
    SCOPED_TRACE("non-64-hex key skips eviction");
    Discard(cache, cache_dir.Append(FILE_PATH_LITERAL("hash")));

    cache->ListHashesByAppId(
        ExpectHashes({{"appid", "hash"}, {"appid2", kEmptyFileSha256}})
            .Then(Quit()));
    RunLoop();
    EXPECT_TRUE(base::DirectoryExists(cache_dir));
    EXPECT_TRUE(base::PathExists(cache_dir.Append(FILE_PATH_LITERAL("hash"))));
    EXPECT_TRUE(base::PathExists(cache_dir.AppendUTF8(kEmptyFileSha256)));
  }
}

TEST_F(CrxCacheTest, DiscardEviction) {
  const std::string kMismatchedSha256(kSha256HexLength, 'e');
  const std::string kMissingFileSha256(kSha256HexLength, 'a');
  const base::FilePath cache_dir = TempPath("cache_dir");
  scoped_refptr<CrxCache> cache = base::MakeRefCounted<CrxCache>(cache_dir);
  cache->Put(MakeFile(), "appid", kMismatchedSha256, ExpectPathExists());
  cache->Put(MakeFile(), "appid2", kEmptyFileSha256, ExpectPathExists());
  cache->Put(MakeFile(), "appid3", kMissingFileSha256,
             ExpectPathExists().Then(Quit()));
  RunLoop();
  ASSERT_TRUE(base::DeleteFile(cache_dir.AppendUTF8(kMissingFileSha256)));

  // External paths do not evict cached entries even when an entry's digest is
  // mismatched. An external file and its empty parent directory are deleted.
  const base::FilePath uncached_dir = TempPath("uncached_dir");
  ASSERT_TRUE(base::CreateDirectory(uncached_dir));
  const base::FilePath uncached_file =
      uncached_dir.Append(FILE_PATH_LITERAL("file"));
  ASSERT_TRUE(base::WriteFile(uncached_file, "data"));
  Discard(cache, uncached_file);
  EXPECT_FALSE(base::PathExists(uncached_file));
  EXPECT_FALSE(base::DirectoryExists(uncached_dir));

  // A nested path inside `cache_dir` is neither deleted nor treated as a
  // cached entry key, even when its basename matches a mismatched entry.
  const base::FilePath nested_dir = cache_dir.Append(FILE_PATH_LITERAL("sub"));
  ASSERT_TRUE(base::CreateDirectory(nested_dir));
  const base::FilePath nested_file = nested_dir.AppendUTF8(kMismatchedSha256);
  ASSERT_TRUE(base::WriteFile(nested_file, "nested"));
  Discard(cache, nested_file);
  EXPECT_TRUE(base::PathExists(nested_file));

  cache->ListHashesByAppId(ExpectHashes({{"appid", kMismatchedSha256},
                                         {"appid2", kEmptyFileSha256},
                                         {"appid3", kMissingFileSha256}})
                               .Then(Quit()));
  RunLoop();

  // A valid cached entry whose SHA-256 matches its key is preserved.
  Discard(cache, cache_dir.AppendUTF8(kEmptyFileSha256));
  // A corrupted cached entry whose SHA-256 does not match its key is evicted.
  Discard(cache, cache_dir.AppendUTF8(kMismatchedSha256));
  // A cached entry whose file is missing from disk is evicted from metadata.
  Discard(cache, cache_dir.AppendUTF8(kMissingFileSha256));
  // Discarding an already-evicted cache path is a no-op and keeps `cache_dir`.
  Discard(cache, cache_dir.AppendUTF8(kMismatchedSha256));

  cache->GetByHash(kMismatchedSha256,
                   ExpectError(UnpackerError::kCrxCacheFileNotCached));
  cache->GetByHash(kMissingFileSha256,
                   ExpectError(UnpackerError::kCrxCacheFileNotCached));
  cache->GetByHash(kEmptyFileSha256, ExpectPathExists());
  cache->ListHashesByAppId(
      ExpectHashes({{"appid2", kEmptyFileSha256}}).Then(Quit()));
  RunLoop();
  EXPECT_TRUE(base::DirectoryExists(cache_dir));
  EXPECT_FALSE(base::PathExists(cache_dir.AppendUTF8(kMismatchedSha256)));
  EXPECT_TRUE(base::PathExists(cache_dir.AppendUTF8(kEmptyFileSha256)));
  EXPECT_EQ(PersistedAppId(cache_dir, kMismatchedSha256), std::nullopt);
  EXPECT_EQ(PersistedAppId(cache_dir, kMissingFileSha256), std::nullopt);
  EXPECT_EQ(PersistedAppId(cache_dir, kEmptyFileSha256), "appid2");

  cache.reset();
  scoped_refptr<CrxCache> cache2 = base::MakeRefCounted<CrxCache>(cache_dir);
  cache2->ListHashesByAppId(
      ExpectHashes({{"appid2", kEmptyFileSha256}}).Then(Quit()));
  RunLoop();
}

}  // namespace update_client
