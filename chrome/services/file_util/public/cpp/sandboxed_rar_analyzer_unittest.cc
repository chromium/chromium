// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/services/file_util/public/cpp/sandboxed_rar_analyzer.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/base_paths.h"
#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/files/file.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/numerics/byte_conversions.h"
#include "base/numerics/safe_conversions.h"
#include "base/path_service.h"
#include "base/run_loop.h"
#include "base/strings/utf_string_conversions.h"
#include "build/build_config.h"
#include "chrome/common/chrome_paths.h"
#include "chrome/common/safe_browsing/archive_analyzer_results.h"
#include "chrome/services/file_util/fake_file_util_service.h"
#include "chrome/services/file_util/file_util_service.h"
#include "components/enterprise/obfuscation/core/download_obfuscator.h"
#include "components/enterprise/obfuscation/core/utils.h"
#include "components/safe_browsing/core/common/features.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_utils.h"
#include "crypto/hash.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace safe_browsing {
namespace {

#define CDRDT(x) safe_browsing::ClientDownloadRequest_DownloadType_##x

using ::testing::_;
using ::testing::UnorderedElementsAre;

class SandboxedRarAnalyzerTest : public testing::Test {
 protected:
  // Constants for validating the data reported by the analyzer.
  struct BinaryData {
    const char* file_path;
    safe_browsing::ClientDownloadRequest_DownloadType download_type;
    base::raw_span<const unsigned char> sha256_digest;
    bool has_signature;
    bool has_image_headers;
    int64_t length;
  };

 public:
  SandboxedRarAnalyzerTest()
      : task_environment_(content::BrowserTaskEnvironment::IO_MAINLOOP) {}

  void AnalyzeFile(const base::FilePath& path,
                   safe_browsing::ArchiveAnalyzerResults* results) {
    AnalyzeFile(path, /*password=*/std::nullopt, results);
  }

  void AnalyzeFile(const base::FilePath& path,
                   std::optional<const std::string> password,
                   safe_browsing::ArchiveAnalyzerResults* results) {
    mojo::PendingRemote<chrome::mojom::FileUtilService> remote;
    FileUtilService service(remote.InitWithNewPipeAndPassReceiver());
    base::RunLoop run_loop;
    ResultsGetter results_getter(run_loop.QuitClosure(), results);
    std::unique_ptr<SandboxedRarAnalyzer, base::OnTaskRunnerDeleter> analyzer =
        SandboxedRarAnalyzer::CreateAnalyzer(path, /*password=*/password,
                                             results_getter.GetCallback(),
                                             std::move(remote));
    analyzer->Start();
    run_loop.Run();
  }

  void RunObfuscatedAnalyzer(const base::FilePath& file_path,
                             std::optional<const std::string> password,
                             safe_browsing::ArchiveAnalyzerResults* results) {
    mojo::PendingRemote<chrome::mojom::FileUtilService> remote;
    FileUtilService service(remote.InitWithNewPipeAndPassReceiver());
    base::RunLoop run_loop;
    ResultsGetter results_getter(run_loop.QuitClosure(), results);
    std::unique_ptr<SandboxedRarAnalyzer, base::OnTaskRunnerDeleter> analyzer =
        SandboxedRarAnalyzer::CreateObfuscatedAnalyzer(
            file_path, password, results_getter.GetCallback(),
            std::move(remote));
    analyzer->Start();
    run_loop.Run();
  }

  void ObfuscateFile(const base::FilePath& input_path,
                     const base::FilePath& output_path) {
    base::File input_file(input_path,
                          base::File::FLAG_OPEN | base::File::FLAG_READ);
    ASSERT_TRUE(input_file.IsValid());
    base::File output_file(
        output_path, base::File::FLAG_CREATE_ALWAYS | base::File::FLAG_WRITE);
    ASSERT_TRUE(output_file.IsValid());

    enterprise_obfuscation::DownloadObfuscator obfuscator;
    int64_t file_size = input_file.GetLength();
    std::vector<uint8_t> content(file_size);
    ASSERT_TRUE(input_file.Read(0, base::span(content)).has_value());

    auto result = obfuscator.ObfuscateChunk(content, true);
    ASSERT_TRUE(result.has_value());
    output_file.WriteAtCurrentPos(base::span(result.value()));
  }

  base::FilePath GetFilePath(const char* file_name) {
    base::FilePath test_data;
    EXPECT_TRUE(base::PathService::Get(chrome::DIR_TEST_DATA, &test_data));
    return test_data.AppendASCII("safe_browsing")
        .AppendASCII("rar")
        .AppendASCII(file_name);
  }
  // Verifies expectations about a binary found by the analyzer.
  void ExpectBinary(
      const BinaryData& data,
      const safe_browsing::ClientDownloadRequest_ArchivedBinary& binary) {
    ASSERT_TRUE(binary.has_file_path());
    EXPECT_EQ(data.file_path, binary.file_path());
    ASSERT_TRUE(binary.has_download_type());
    EXPECT_EQ(data.download_type, binary.download_type());
    ASSERT_TRUE(binary.has_digests());
    EXPECT_EQ(data.sha256_digest,
              base::as_byte_span(binary.digests().sha256()));
    ASSERT_TRUE(binary.has_length());
    EXPECT_EQ(data.length, binary.length());

    ASSERT_EQ(data.has_signature, binary.has_signature());
    ASSERT_EQ(data.has_image_headers, binary.has_image_headers());
  }

  static constexpr auto kNotARarSignature = std::to_array<unsigned char>(
      {0x11, 0x76, 0x44, 0x5c, 0x05, 0x7b, 0x65, 0xb7, 0x06, 0x90, 0xa1,
       0xc1, 0xa7, 0xdf, 0x08, 0x46, 0x96, 0x10, 0xfe, 0xb5, 0x59, 0xfe,
       0x9c, 0x7d, 0xe3, 0x0a, 0x7d, 0xc3, 0xde, 0xdb, 0xba, 0xb3});
  static constexpr auto kSignedExeSignature = std::to_array<unsigned char>(
      {0xe1, 0x1f, 0xfa, 0x0c, 0x9f, 0x25, 0x23, 0x44, 0x53, 0xa9, 0xed,
       0xd1, 0xcb, 0x25, 0x1d, 0x46, 0x10, 0x7f, 0x34, 0xb5, 0x36, 0xad,
       0x74, 0x64, 0x2a, 0x85, 0x84, 0xac, 0xa8, 0xc1, 0xa8, 0xce});

  static const BinaryData kNotARar;
  static const BinaryData kSignedExe;

 private:
  // A helper that provides a SandboxedRarAnalyzer::ResultCallback that will
  // store a copy of an analyzer's results and then run a closure.
  class ResultsGetter {
   public:
    ResultsGetter(const base::RepeatingClosure& next_closure,
                  safe_browsing::ArchiveAnalyzerResults* results)
        : next_closure_(next_closure), results_(results) {}

    ResultsGetter(const ResultsGetter&) = delete;
    ResultsGetter& operator=(const ResultsGetter&) = delete;

    SandboxedRarAnalyzer::ResultCallback GetCallback() {
      return base::BindOnce(&ResultsGetter::ResultsCallback,
                            base::Unretained(this));
    }

   private:
    void ResultsCallback(const safe_browsing::ArchiveAnalyzerResults& results) {
      *results_ = results;
      next_closure_.Run();
    }

    base::RepeatingClosure next_closure_;
    raw_ptr<safe_browsing::ArchiveAnalyzerResults> results_;
  };
  content::BrowserTaskEnvironment task_environment_;
};

// static
const SandboxedRarAnalyzerTest::BinaryData SandboxedRarAnalyzerTest::kNotARar =
    {
        "not_a_rar.rar", CDRDT(ARCHIVE), kNotARarSignature, false, false, 18,
};

const SandboxedRarAnalyzerTest::BinaryData
    SandboxedRarAnalyzerTest::kSignedExe = {
        "signed.exe",
        CDRDT(WIN_EXECUTABLE),
        kSignedExeSignature,
#if BUILDFLAG(IS_WIN)
        true,
        true,
#else
        false,
        false,
#endif
        37768,
};

TEST_F(SandboxedRarAnalyzerTest, AnalyzeBenignRar) {
  base::FilePath path;
  ASSERT_NO_FATAL_FAILURE(path = GetFilePath("small_archive.rar"));

  safe_browsing::ArchiveAnalyzerResults results;
  AnalyzeFile(path, &results);

  ASSERT_TRUE(results.success);
  EXPECT_FALSE(results.has_executable);
  EXPECT_EQ(results.archived_binary.size(), 1);
  EXPECT_EQ(results.archived_binary[0].file_path(), "limerick.txt");
  EXPECT_FALSE(results.archived_binary[0].is_executable());
  EXPECT_FALSE(results.archived_binary[0].is_archive());
  EXPECT_TRUE(results.archived_archive_filenames.empty());
}

TEST_F(SandboxedRarAnalyzerTest, AnalyzeEncryptedRar) {
  // Can list files inside an archive that has password protected data.
  // passwd1234.rar contains 1 file: signed.exe
  base::FilePath path;
  ASSERT_NO_FATAL_FAILURE(path = GetFilePath("passwd1234.rar"));

  safe_browsing::ArchiveAnalyzerResults results;
  AnalyzeFile(path, &results);

  ASSERT_TRUE(results.success);
  EXPECT_TRUE(results.has_executable);
  ASSERT_EQ(results.archived_binary.size(), 1);
  EXPECT_EQ(results.archived_binary[0].file_path(), "signed.exe");
  EXPECT_TRUE(results.archived_binary[0].is_executable());
  EXPECT_FALSE(results.archived_binary[0].is_archive());
  EXPECT_TRUE(results.archived_archive_filenames.empty());
}

TEST_F(SandboxedRarAnalyzerTest, AnalyzeEncryptedRarWithCorrectPassword) {
  // Can list files inside an archive that has password protected data.
  // passwd1234.rar contains 1 file: signed.exe
  base::FilePath path;
  ASSERT_NO_FATAL_FAILURE(path = GetFilePath("passwd1234.rar"));

  safe_browsing::ArchiveAnalyzerResults results;
  AnalyzeFile(path, /*password=*/"1234", &results);

  ASSERT_TRUE(results.success);
  EXPECT_TRUE(results.has_executable);
  ASSERT_EQ(results.archived_binary.size(), 1);
  EXPECT_EQ(results.archived_binary[0].file_path(), "signed.exe");
  ExpectBinary(kSignedExe, results.archived_binary.Get(0));
  EXPECT_TRUE(results.archived_binary[0].is_executable());
  EXPECT_FALSE(results.archived_binary[0].is_archive());
  EXPECT_TRUE(results.archived_archive_filenames.empty());

  EXPECT_TRUE(results.encryption_info.is_encrypted);
  EXPECT_TRUE(results.encryption_info.is_top_level_encrypted);
  EXPECT_EQ(results.encryption_info.password_status,
            EncryptionInfo::kKnownCorrect);
}

TEST_F(SandboxedRarAnalyzerTest, AnalyzeEncryptedRarWithIncorrectPassword) {
  // Can list files inside an archive that has password protected data.
  // passwd1234.rar contains 1 file: signed.exe
  base::FilePath path;
  ASSERT_NO_FATAL_FAILURE(path = GetFilePath("passwd1234.rar"));

  safe_browsing::ArchiveAnalyzerResults results;
  AnalyzeFile(path, /*password=*/"5678", &results);

  ASSERT_TRUE(results.success);
  EXPECT_TRUE(results.has_executable);
  ASSERT_EQ(results.archived_binary.size(), 1);
  EXPECT_EQ(results.archived_binary[0].file_path(), "signed.exe");
  EXPECT_TRUE(results.archived_binary[0].is_executable());
  EXPECT_FALSE(results.archived_binary[0].is_archive());
  EXPECT_TRUE(results.archived_archive_filenames.empty());

  EXPECT_TRUE(results.encryption_info.is_encrypted);
  EXPECT_TRUE(results.encryption_info.is_top_level_encrypted);
  EXPECT_EQ(results.encryption_info.password_status,
            EncryptionInfo::kKnownIncorrect);
}

TEST_F(SandboxedRarAnalyzerTest, AnalyzeEncryptedRarMaxIterationCount) {
  // Can quickly enumerate entries in an archive whose encrypted file headers
  // specify the maximum permitted KDF iteration count, even though no
  // password is supplied. Key derivation is unnecessary in this case because
  // there is no candidate password to verify.
  // encrypted_high_kdf.rar contains: e0.dat .. e7.dat (encrypted), payload.exe
  base::FilePath path;
  ASSERT_NO_FATAL_FAILURE(path = GetFilePath("encrypted_high_kdf.rar"));

  safe_browsing::ArchiveAnalyzerResults results;
  AnalyzeFile(path, &results);

  ASSERT_TRUE(results.success);
  EXPECT_TRUE(results.has_executable);
  ASSERT_EQ(results.archived_binary.size(), 9);
  EXPECT_EQ(results.archived_binary[0].file_path(), "e0.dat");
  EXPECT_TRUE(results.archived_binary[0].is_encrypted());
  EXPECT_EQ(results.archived_binary[7].file_path(), "e7.dat");
  EXPECT_TRUE(results.archived_binary[7].is_encrypted());
  EXPECT_EQ(results.archived_binary[8].file_path(), "payload.exe");
  EXPECT_TRUE(results.archived_binary[8].is_executable());
  EXPECT_FALSE(results.archived_binary[8].is_encrypted());

  EXPECT_TRUE(results.encryption_info.is_encrypted);
  EXPECT_EQ(results.encryption_info.password_status,
            EncryptionInfo::kKnownIncorrect);
}

TEST_F(SandboxedRarAnalyzerTest, AnalyzeRarWithPasswordMultipleFiles) {
  // Can list files inside an archive that has password protected data.
  // passwd1234_two_files.rar contains 2 files: signed.exe and text.txt
  base::FilePath path;
  ASSERT_NO_FATAL_FAILURE(path = GetFilePath("passwd1234_two_files.rar"));

  safe_browsing::ArchiveAnalyzerResults results;
  AnalyzeFile(path, &results);

  ASSERT_TRUE(results.success);
  EXPECT_TRUE(results.has_executable);
  ASSERT_EQ(results.archived_binary.size(), 2);
  EXPECT_EQ(results.archived_binary[0].file_path(), "signed.exe");
  EXPECT_TRUE(results.archived_binary[0].is_executable());
  EXPECT_FALSE(results.archived_binary[0].is_archive());
  EXPECT_EQ(results.archived_binary[1].file_path(), "text.txt");
  EXPECT_FALSE(results.archived_binary[1].is_executable());
  EXPECT_FALSE(results.archived_binary[1].is_archive());
  EXPECT_TRUE(results.archived_archive_filenames.empty());
}

TEST_F(SandboxedRarAnalyzerTest, AnalyzeRar4WithManyEncryptedEntries) {
  // v4_many_encrypted.rar is a RAR 4.x archive containing 500 zero-length
  // encrypted entries, each with a distinct salt. Analysis should enumerate
  // every entry without spending unbounded time on key derivation.
  base::FilePath path;
  ASSERT_NO_FATAL_FAILURE(path = GetFilePath("v4_many_encrypted.rar"));

  safe_browsing::ArchiveAnalyzerResults results;
  AnalyzeFile(path, &results);

  ASSERT_TRUE(results.success);
  EXPECT_TRUE(results.has_executable);
  EXPECT_EQ(500, results.archived_binary.size());
  EXPECT_TRUE(results.encryption_info.is_encrypted);
}

TEST_F(SandboxedRarAnalyzerTest, AnalyzeRarContainingExecutable) {
  // Can detect when .rar contains executable files.
  // has_exe.rar contains 1 file: signed.exe
  base::FilePath path;
  ASSERT_NO_FATAL_FAILURE(path = GetFilePath("has_exe.rar"));

  safe_browsing::ArchiveAnalyzerResults results;
  AnalyzeFile(path, &results);

  ASSERT_TRUE(results.success);
  EXPECT_TRUE(results.has_executable);
  EXPECT_EQ(1, results.archived_binary.size());
  EXPECT_TRUE(results.archived_archive_filenames.empty());
  ExpectBinary(kSignedExe, results.archived_binary.Get(0));
}

TEST_F(SandboxedRarAnalyzerTest, AnalyzeTextAsRar) {
  // Catches when a file isn't a a valid RAR file.
  base::FilePath path;
  ASSERT_NO_FATAL_FAILURE(path = GetFilePath(kNotARar.file_path));

  safe_browsing::ArchiveAnalyzerResults results;
  AnalyzeFile(path, &results);

  ASSERT_FALSE(results.success);
  EXPECT_FALSE(results.has_executable);
  EXPECT_TRUE(results.archived_binary.empty());
  EXPECT_TRUE(results.archived_archive_filenames.empty());
}

TEST_F(SandboxedRarAnalyzerTest, AnalyzeRarContainingArchive) {
  // Can detect when .rar contains other archive files.
  // has_archive.rar contains 1 file: empty.zip
  base::FilePath path;
  ASSERT_NO_FATAL_FAILURE(path = GetFilePath("has_archive.rar"));

  safe_browsing::ArchiveAnalyzerResults results;
  AnalyzeFile(path, &results);

  ASSERT_TRUE(results.success);
  EXPECT_FALSE(results.has_executable);
  EXPECT_EQ(0, results.archived_binary.size());
  EXPECT_EQ(0u, results.archived_archive_filenames.size());
}

TEST_F(SandboxedRarAnalyzerTest, AnalyzeRarContainingAssortmentOfFiles) {
  // Can detect when .rar contains a mix of different intereting types.
  // has_exe_rar_text_zip.rar contains: signed.exe, not_a_rar.rar, text.txt,
  // empty.zip
  base::FilePath path;
  ASSERT_NO_FATAL_FAILURE(path = GetFilePath("has_exe_rar_text_zip.rar"));

  safe_browsing::ArchiveAnalyzerResults results;
  AnalyzeFile(path, &results);

  ASSERT_TRUE(results.success);
  EXPECT_TRUE(results.has_executable);
  EXPECT_EQ(3, results.archived_binary.size());
  ExpectBinary(kSignedExe, results.archived_binary.Get(0));
  ExpectBinary(kNotARar, results.archived_binary.Get(1));
  EXPECT_EQ(results.archived_binary[2].file_path(), "text.txt");
  EXPECT_FALSE(results.archived_binary[2].is_executable());
  EXPECT_FALSE(results.archived_binary[2].is_archive());
  EXPECT_EQ(1u, results.archived_archive_filenames.size());

  EXPECT_THAT(
      results.archived_archive_filenames,
      UnorderedElementsAre(base::FilePath(FILE_PATH_LITERAL("not_a_rar.rar"))));
}

TEST_F(SandboxedRarAnalyzerTest,
       AnalyzeRarContainingExecutableWithContentInspection) {
  // Can detect when .rar contains executable files.
  // has_exe.rar contains 1 file: signed.exe
  base::FilePath path;
  ASSERT_NO_FATAL_FAILURE(path = GetFilePath("has_exe.rar"));

  safe_browsing::ArchiveAnalyzerResults results;
  AnalyzeFile(path, &results);

  ASSERT_TRUE(results.success);
  EXPECT_TRUE(results.has_executable);
  EXPECT_EQ(1, results.archived_binary.size());
  EXPECT_TRUE(results.archived_archive_filenames.empty());

  const safe_browsing::ClientDownloadRequest_ArchivedBinary& binary =
      results.archived_binary.Get(0);
  ASSERT_TRUE(binary.has_file_path());
  EXPECT_EQ(kSignedExe.file_path, binary.file_path());
  ASSERT_TRUE(binary.has_download_type());
  EXPECT_EQ(kSignedExe.download_type, binary.download_type());
  // If we're doing content inspection, we expect to have digests.
  ASSERT_TRUE(binary.has_digests());
  ASSERT_TRUE(binary.has_length());
  EXPECT_EQ(kSignedExe.length, binary.length());

#if BUILDFLAG(IS_WIN)
  // On windows, we should also have a signature and image header
  ASSERT_TRUE(binary.has_signature());
  ASSERT_TRUE(binary.has_image_headers());
#else
  ASSERT_FALSE(binary.has_signature());
  ASSERT_FALSE(binary.has_image_headers());
#endif
}

TEST_F(SandboxedRarAnalyzerTest, AnalyzeMultipartRarContainingExecutable) {
  base::FilePath path;
  // Contains one part of an exe file.
  ASSERT_NO_FATAL_FAILURE(path = GetFilePath("multipart.part0001.rar"));

  safe_browsing::ArchiveAnalyzerResults results;
  AnalyzeFile(path, &results);

  ASSERT_TRUE(results.success);
  ASSERT_TRUE(results.has_executable);
  EXPECT_EQ(1, results.archived_binary.size());
  EXPECT_TRUE(results.archived_archive_filenames.empty());
}

TEST_F(SandboxedRarAnalyzerTest,
       AnalyzeMultipartRarContainingMultipleExecutables) {
  base::FilePath path;
  // Contains one part of two different exe files.
  ASSERT_NO_FATAL_FAILURE(
      path = GetFilePath("multipart_multiple_file.part0002.rar"));

  safe_browsing::ArchiveAnalyzerResults results;
  AnalyzeFile(path, &results);

  ASSERT_TRUE(results.success);
  ASSERT_TRUE(results.has_executable);
  EXPECT_EQ(2, results.archived_binary.size());
  EXPECT_TRUE(results.archived_archive_filenames.empty());
}

TEST_F(SandboxedRarAnalyzerTest, AnalyzeRarWithAsterisk) {
  // Verifies that a file named "*" doesn't trigger the exact match early exit
  // in UnRAR, which would cause subsequent files to be skipped.
  // See crbug.com/506473226.
  // bypass.rar contains: "*", "evil.exe"
  base::FilePath path;
  ASSERT_NO_FATAL_FAILURE(path = GetFilePath("bypass.rar"));

  safe_browsing::ArchiveAnalyzerResults results;
  AnalyzeFile(path, &results);

  ASSERT_TRUE(results.success);
  EXPECT_TRUE(results.has_executable);
  // Both "*" and "evil.exe" should be found.
  EXPECT_THAT(
      results.archived_binary,
      testing::UnorderedElementsAre(
          testing::Property(
              &safe_browsing::ClientDownloadRequest_ArchivedBinary::file_path,
              testing::Eq("*")),
          testing::Property(
              &safe_browsing::ClientDownloadRequest_ArchivedBinary::file_path,
              testing::Eq("evil.exe"))));
}

TEST_F(SandboxedRarAnalyzerTest, AnalyzeRarWithLargeDictionaryEntry) {
  // Verifies that an entry whose declared dictionary size exceeds UnRAR's
  // default limit doesn't cause subsequent entries to be skipped.
  // large_dictionary.rar contains: "readme.txt", "dummy.bin" (declares an
  // 8 GiB dictionary), "evil.exe".
  base::FilePath path;
  ASSERT_NO_FATAL_FAILURE(path = GetFilePath("large_dictionary.rar"));

  safe_browsing::ArchiveAnalyzerResults results;
  AnalyzeFile(path, &results);

  ASSERT_TRUE(results.success);
  EXPECT_TRUE(results.has_executable);
  // All three entries should be enumerated.
  EXPECT_THAT(
      results.archived_binary,
      testing::UnorderedElementsAre(
          testing::Property(
              &safe_browsing::ClientDownloadRequest_ArchivedBinary::file_path,
              testing::Eq("readme.txt")),
          testing::Property(
              &safe_browsing::ClientDownloadRequest_ArchivedBinary::file_path,
              testing::Eq("dummy.bin")),
          testing::Property(
              &safe_browsing::ClientDownloadRequest_ArchivedBinary::file_path,
              testing::Eq("evil.exe"))));
}

TEST_F(SandboxedRarAnalyzerTest, AnalyzeRarWithSolidDictionaryGrowth) {
  // Verifies that a solid entry whose declared dictionary size exceeds the
  // already-allocated unpack window is rejected cleanly instead of triggering
  // a fatal abort in Unpack::Init().
  // solid_dictionary_growth.rar contains: "readme.txt" (128 KiB dictionary,
  // allocating a 256 KiB window), "dummy.bin" (solid entry declaring a 512 KiB
  // dictionary), "evil.exe".
  base::FilePath path;
  ASSERT_NO_FATAL_FAILURE(path = GetFilePath("solid_dictionary_growth.rar"));

  safe_browsing::ArchiveAnalyzerResults results;
  AnalyzeFile(path, &results);

  EXPECT_FALSE(results.success);
  EXPECT_EQ(results.analysis_result,
            safe_browsing::ArchiveAnalysisResult::kFailedDuringIteration);
  EXPECT_FALSE(results.has_executable);
  EXPECT_THAT(
      results.archived_binary,
      testing::UnorderedElementsAre(testing::Property(
          &safe_browsing::ClientDownloadRequest_ArchivedBinary::file_path,
          testing::Eq("readme.txt"))));
}

TEST_F(SandboxedRarAnalyzerTest, CanDeleteDuringExecution) {
  base::FilePath file_path;
  ASSERT_NO_FATAL_FAILURE(file_path = GetFilePath("small_archive.rar"));
  base::FilePath temp_path;
  ASSERT_TRUE(base::CreateTemporaryFile(&temp_path));
  ASSERT_TRUE(base::CopyFile(file_path, temp_path));

  mojo::PendingRemote<chrome::mojom::FileUtilService> remote;
  base::RunLoop run_loop;

  FakeFileUtilService service(remote.InitWithNewPipeAndPassReceiver());
  EXPECT_CALL(service.GetSafeArchiveAnalyzer(), AnalyzeRarFile(_, _, _, _))
      .WillOnce([&](base::File rar_file,
                    const std::optional<std::string>& password,
                    mojo::PendingRemote<chrome::mojom::TemporaryFileGetter>
                        temp_file_getter,
                    chrome::mojom::SafeArchiveAnalyzer::AnalyzeRarFileCallback
                        callback) {
        EXPECT_TRUE(base::DeleteFile(temp_path));
        std::move(callback).Run(safe_browsing::ArchiveAnalyzerResults());
        run_loop.Quit();
      });
  std::unique_ptr<SandboxedRarAnalyzer, base::OnTaskRunnerDeleter> analyzer =
      SandboxedRarAnalyzer::CreateAnalyzer(temp_path, /*password=*/std::nullopt,
                                           base::DoNothing(),
                                           std::move(remote));
  analyzer->Start();
  run_loop.Run();
}

TEST_F(SandboxedRarAnalyzerTest, InvalidPath) {
  base::FilePath path;
  ASSERT_NO_FATAL_FAILURE(path = GetFilePath("does_not_exist"));
  safe_browsing::ArchiveAnalyzerResults results;
  AnalyzeFile(path, &results);
  EXPECT_FALSE(results.success);
  EXPECT_EQ(results.analysis_result,
            safe_browsing::ArchiveAnalysisResult::kFailedToOpen);
}

TEST_F(SandboxedRarAnalyzerTest, HeaderEncryptionCorrectPassword) {
  base::FilePath path;
  ASSERT_NO_FATAL_FAILURE(path =
                              GetFilePath("header_encryption_passwd1234.rar"));

  safe_browsing::ArchiveAnalyzerResults results;
  AnalyzeFile(path, /*password=*/"1234", &results);

  ASSERT_TRUE(results.success);
  EXPECT_TRUE(results.has_executable);
  ASSERT_EQ(results.archived_binary.size(), 1);
  EXPECT_EQ(results.archived_binary[0].file_path(), "signed.exe");
  ExpectBinary(kSignedExe, results.archived_binary.Get(0));
  EXPECT_TRUE(results.archived_binary[0].is_executable());
  EXPECT_FALSE(results.archived_binary[0].is_archive());
  EXPECT_TRUE(results.archived_archive_filenames.empty());

  EXPECT_TRUE(results.encryption_info.is_encrypted);
  EXPECT_TRUE(results.encryption_info.is_top_level_encrypted);
  EXPECT_EQ(results.encryption_info.password_status,
            EncryptionInfo::kKnownCorrect);
}

TEST_F(SandboxedRarAnalyzerTest, HeaderEncryptionIncorrectPassword) {
  base::FilePath path;
  ASSERT_NO_FATAL_FAILURE(path =
                              GetFilePath("header_encryption_passwd1234.rar"));

  safe_browsing::ArchiveAnalyzerResults results;
  AnalyzeFile(path, /*password=*/"5678", &results);

  ASSERT_FALSE(results.success);
  EXPECT_FALSE(results.has_executable);
  ASSERT_EQ(results.archived_binary.size(), 0);

  EXPECT_TRUE(results.encryption_info.is_encrypted);
  EXPECT_TRUE(results.encryption_info.is_top_level_encrypted);
  EXPECT_EQ(results.encryption_info.password_status,
            EncryptionInfo::kKnownIncorrect);
}

TEST_F(SandboxedRarAnalyzerTest, HeaderEncryptionNoPassword) {
  base::FilePath path;
  ASSERT_NO_FATAL_FAILURE(path =
                              GetFilePath("header_encryption_passwd1234.rar"));

  safe_browsing::ArchiveAnalyzerResults results;
  AnalyzeFile(path, /*password=*/std::nullopt, &results);

  ASSERT_FALSE(results.success);
  EXPECT_FALSE(results.has_executable);
  ASSERT_EQ(results.archived_binary.size(), 0);

  EXPECT_TRUE(results.encryption_info.is_encrypted);
  EXPECT_TRUE(results.encryption_info.is_top_level_encrypted);
  EXPECT_EQ(results.encryption_info.password_status,
            EncryptionInfo::kKnownIncorrect);
}

TEST_F(SandboxedRarAnalyzerTest, ObfuscatedEncryptedRar) {
  base::FilePath original_path;
  ASSERT_NO_FATAL_FAILURE(original_path = GetFilePath("passwd1234.rar"));
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath temp_path = temp_dir.GetPath().AppendASCII("obfuscated.rar");

  ObfuscateFile(original_path, temp_path);

  safe_browsing::ArchiveAnalyzerResults results;
  RunObfuscatedAnalyzer(temp_path, "1234", &results);
  ASSERT_TRUE(results.success);
  EXPECT_TRUE(results.has_executable);
  ASSERT_EQ(results.archived_binary.size(), 1);
  EXPECT_EQ(results.archived_binary[0].file_path(), "signed.exe");
  EXPECT_TRUE(results.archived_binary[0].is_executable());
  EXPECT_FALSE(results.archived_binary[0].is_archive());
  EXPECT_TRUE(results.archived_archive_filenames.empty());

  EXPECT_TRUE(results.encryption_info.is_encrypted);
  EXPECT_TRUE(results.encryption_info.is_top_level_encrypted);
  EXPECT_EQ(results.encryption_info.password_status,
            EncryptionInfo::kKnownCorrect);
}

TEST_F(SandboxedRarAnalyzerTest, ObfuscatedEncryptedRarWrongPassword) {
  base::FilePath original_path;
  ASSERT_NO_FATAL_FAILURE(original_path = GetFilePath("passwd1234.rar"));
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath temp_path = temp_dir.GetPath().AppendASCII("obfuscated.rar");

  ObfuscateFile(original_path, temp_path);

  safe_browsing::ArchiveAnalyzerResults results;
  RunObfuscatedAnalyzer(temp_path, "5678", &results);

  ASSERT_TRUE(results.success);
  EXPECT_TRUE(results.has_executable);
  ASSERT_EQ(results.archived_binary.size(), 1);
  EXPECT_EQ(results.archived_binary[0].file_path(), "signed.exe");
  EXPECT_TRUE(results.archived_binary[0].is_executable());
  EXPECT_FALSE(results.archived_binary[0].is_archive());
  EXPECT_TRUE(results.archived_archive_filenames.empty());

  EXPECT_TRUE(results.encryption_info.is_encrypted);
  EXPECT_TRUE(results.encryption_info.is_top_level_encrypted);
  EXPECT_EQ(results.encryption_info.password_status,
            EncryptionInfo::kKnownIncorrect);
}

TEST_F(SandboxedRarAnalyzerTest, ObfuscatedNestedRar) {
  base::FilePath original_path;
  ASSERT_NO_FATAL_FAILURE(original_path =
                              GetFilePath("has_exe_rar_text_zip.rar"));
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath temp_path = temp_dir.GetPath().AppendASCII("obfuscated.rar");

  ObfuscateFile(original_path, temp_path);

  safe_browsing::ArchiveAnalyzerResults results;
  RunObfuscatedAnalyzer(temp_path, "", &results);

  ASSERT_TRUE(results.success);
  EXPECT_TRUE(results.has_executable);
  // Expect 3 binaries, matching AnalyzeRarContainingAssortmentOfFiles.
  // empty.zip is successfully analyzed (and empty), so it's not reported as a
  // binary.
  EXPECT_EQ(3, results.archived_binary.size());

  bool found_signed_exe = false;
  bool found_not_a_rar = false;
  bool found_text_txt = false;

  for (const auto& binary : results.archived_binary) {
    if (binary.file_path() == "signed.exe") {
      found_signed_exe = true;
      EXPECT_TRUE(binary.is_executable());
      EXPECT_FALSE(binary.is_archive());
    } else if (binary.file_path() == "not_a_rar.rar") {
      found_not_a_rar = true;
      EXPECT_FALSE(binary.is_executable());
      EXPECT_TRUE(binary.is_archive());
    } else if (binary.file_path() == "text.txt") {
      found_text_txt = true;
      EXPECT_FALSE(binary.is_executable());
      EXPECT_FALSE(binary.is_archive());
    }
  }

  EXPECT_TRUE(found_signed_exe);
  EXPECT_TRUE(found_not_a_rar);
  EXPECT_TRUE(found_text_txt);

  EXPECT_EQ(1u, results.archived_archive_filenames.size());
  EXPECT_THAT(
      results.archived_archive_filenames,
      UnorderedElementsAre(base::FilePath(FILE_PATH_LITERAL("not_a_rar.rar"))));
}

constexpr auto kRar5ZeroVint = std::to_array<uint8_t>({0});
constexpr uint64_t kRar5HeaderFlagData = 2u;
constexpr size_t kRar5BlockPaddingBytes = 1050;

class Rar5BitWriter {
 public:
  void Put(uint32_t value, int nbits) {
    ASSERT_GE(nbits, 0);
    ASSERT_LE(nbits, 32);
    acc_ = (acc_ << nbits) | (value & ((uint64_t{1} << nbits) - 1));
    pending_bits_ += nbits;
    total_bits_ += static_cast<size_t>(nbits);
    while (pending_bits_ >= 8) {
      pending_bits_ -= 8;
      buf_.push_back(static_cast<uint8_t>((acc_ >> pending_bits_) & 0xffu));
    }
    acc_ &= (uint64_t{1} << pending_bits_) - 1;
  }

  std::vector<uint8_t> FinishBytes() const {
    std::vector<uint8_t> out = buf_;
    if (pending_bits_ > 0) {
      out.push_back(
          static_cast<uint8_t>((acc_ << (8 - pending_bits_)) & 0xffu));
    }
    return out;
  }

  size_t total_bits() const { return total_bits_; }

 private:
  std::vector<uint8_t> buf_;
  uint64_t acc_ = 0;
  int pending_bits_ = 0;
  size_t total_bits_ = 0;
};

void AppendRar5Vint(std::vector<uint8_t>& out, uint64_t n) {
  do {
    uint8_t b = static_cast<uint8_t>(n & 0x7fu);
    n >>= 7;
    if (n != 0) {
      b |= 0x80u;
    }
    out.push_back(b);
  } while (n != 0);
}

uint32_t ComputeRar5Crc32(base::span<const uint8_t> data) {
  uint32_t crc = 0xffffffffu;
  for (uint8_t byte : data) {
    crc ^= byte;
    for (int bit = 0; bit < 8; ++bit) {
      crc = (crc >> 1) ^ ((crc & 1u) ? 0xedb88320u : 0u);
    }
  }
  return ~crc;
}

void AppendRar5Header(std::vector<uint8_t>& out,
                      uint64_t htype,
                      uint64_t hflags,
                      base::span<const uint8_t> body,
                      std::optional<uint64_t> data_size = std::nullopt) {
  std::vector<uint8_t> fields;
  AppendRar5Vint(fields, htype);
  AppendRar5Vint(fields, hflags);
  if (hflags & kRar5HeaderFlagData) {
    AppendRar5Vint(fields, data_size.value_or(0));
  }
  fields.insert(fields.end(), body.begin(), body.end());

  std::vector<uint8_t> size_and_fields;
  AppendRar5Vint(size_and_fields, fields.size());
  size_and_fields.insert(size_and_fields.end(), fields.begin(), fields.end());

  const auto crc_bytes =
      base::U32ToLittleEndian(ComputeRar5Crc32(size_and_fields));
  out.insert(out.end(), crc_bytes.begin(), crc_bytes.end());
  out.insert(out.end(), size_and_fields.begin(), size_and_fields.end());
}

void AppendRar5FileEntry(std::vector<uint8_t>& out,
                         std::string_view name,
                         base::span<const uint8_t> packed_data,
                         uint64_t unp_size,
                         uint64_t dict_bits = 3) {
  constexpr uint64_t kRar5HeaderTypeFile = 2;
  constexpr uint64_t kRar5CompMethodNormal = 3;
  const uint64_t comp_info = (kRar5CompMethodNormal << 7) | (dict_bits << 10);
  std::vector<uint8_t> body;
  AppendRar5Vint(body, 0);  // FileFlags (no CRC32).
  AppendRar5Vint(body, unp_size);
  AppendRar5Vint(body, 0x20);  // FileAttr.
  AppendRar5Vint(body, comp_info);
  AppendRar5Vint(body, 1);  // HostOS (Unix).
  AppendRar5Vint(body, name.size());
  body.insert(body.end(), name.begin(), name.end());

  AppendRar5Header(out, kRar5HeaderTypeFile, kRar5HeaderFlagData, body,
                   packed_data.size());
  out.insert(out.end(), packed_data.begin(), packed_data.end());
}

std::vector<uint8_t> StartRar5Archive() {
  static constexpr auto kRar5Signature =
      std::to_array<uint8_t>({'R', 'a', 'r', '!', 0x1a, 0x07, 0x01, 0x00});
  constexpr uint64_t kRar5HeaderTypeMain = 1;
  std::vector<uint8_t> archive(kRar5Signature.begin(), kRar5Signature.end());
  AppendRar5Header(archive, kRar5HeaderTypeMain, /*hflags=*/0, kRar5ZeroVint);
  return archive;
}

void FinishRar5Archive(std::vector<uint8_t>& archive) {
  constexpr uint64_t kRar5HeaderTypeEnd = 5;
  AppendRar5Header(archive, kRar5HeaderTypeEnd, /*hflags=*/0, kRar5ZeroVint);
}

void AppendRar5StoredFileEntry(std::vector<uint8_t>& out,
                               std::string_view name,
                               base::span<const uint8_t> data) {
  constexpr uint64_t kRar5HeaderTypeFile = 2;
  constexpr uint64_t kRar5FileFlagCrc32 = 4;
  std::vector<uint8_t> body;
  AppendRar5Vint(body, kRar5FileFlagCrc32);
  AppendRar5Vint(body, data.size());
  AppendRar5Vint(body, 0x20);  // FileAttr.
  const auto crc_bytes = base::U32ToLittleEndian(ComputeRar5Crc32(data));
  body.insert(body.end(), crc_bytes.begin(), crc_bytes.end());
  AppendRar5Vint(body, 0);  // Compression: stored.
  AppendRar5Vint(body, 1);  // HostOS (Unix).
  AppendRar5Vint(body, name.size());
  body.insert(body.end(), name.begin(), name.end());

  AppendRar5Header(out, kRar5HeaderTypeFile, kRar5HeaderFlagData, body,
                   data.size());
  out.insert(out.end(), data.begin(), data.end());
}

void PutRar5PreLengths(Rar5BitWriter& bw) {
  for (int i = 0; i < 12; ++i) {
    bw.Put(4, 4);
  }
  for (int i = 0; i < 8; ++i) {
    bw.Put(5, 4);
  }
}

void PutRar5ZeroLengths(Rar5BitWriter& bw, int count) {
  constexpr uint32_t kRar5PreCodeZeroShort = 30;
  constexpr uint32_t kRar5PreCodeZeroLong = 31;
  while (count > 0) {
    if (count >= 11) {
      int run = std::min(count, 138);
      bw.Put(kRar5PreCodeZeroLong, 5);
      bw.Put(static_cast<uint32_t>(run - 11), 7);
      count -= run;
    } else if (count >= 3) {
      bw.Put(kRar5PreCodeZeroShort, 5);
      bw.Put(static_cast<uint32_t>(count - 3), 3);
      count = 0;
    } else {
      bw.Put(0, 4);
      --count;
    }
  }
}

std::vector<uint8_t> FinalizeRar5Block(
    const Rar5BitWriter& bw,
    bool last_block,
    std::optional<uint32_t> declared_size = std::nullopt) {
  std::vector<uint8_t> data = bw.FinishBytes();
  uint32_t size =
      declared_size.value_or(base::checked_cast<uint32_t>(data.size()));
  uint32_t size_bytes = (size < 0x100u) ? 1u : (size < 0x10000u ? 2u : 3u);
  uint32_t bit_rem = static_cast<uint32_t>(bw.total_bits() % 8);
  uint8_t flags = static_cast<uint8_t>(((bit_rem == 0 ? 8u : bit_rem) - 1u) |
                                       ((size_bytes - 1u) << 3) |
                                       (last_block ? 0x40u : 0u) | 0x80u);
  uint8_t checksum =
      static_cast<uint8_t>(0x5au ^ flags ^ (size & 0xffu) ^
                           ((size >> 8) & 0xffu) ^ ((size >> 16) & 0xffu));
  std::vector<uint8_t> out = {flags, checksum};
  for (uint32_t i = 0; i < size_bytes; ++i) {
    out.push_back(static_cast<uint8_t>((size >> (8 * i)) & 0xffu));
  }
  out.insert(out.end(), data.begin(), data.end());
  return out;
}

void AppendRar5LiteralsBlock(
    std::vector<uint8_t>& out,
    base::span<const uint8_t> literals,
    bool last_block,
    std::optional<uint32_t> declared_size = std::nullopt) {
  Rar5BitWriter bw;
  PutRar5PreLengths(bw);
  // Assign 8-bit canonical codes (0..255) to all 256 byte literals, and zero
  // lengths to the remaining 174 symbols across LD/DD/LDD/RD tables.
  for (int i = 0; i < 256; ++i) {
    bw.Put(8, 4);
  }
  PutRar5ZeroLengths(bw, 174);
  for (uint8_t b : literals) {
    bw.Put(b, 8);
  }
  std::vector<uint8_t> block = FinalizeRar5Block(bw, last_block, declared_size);
  out.insert(out.end(), block.begin(), block.end());
}

void AppendRar5RepeatsBlock(
    std::vector<uint8_t>& out,
    size_t repeat_count,
    bool last_block,
    std::optional<uint32_t> declared_size = std::nullopt) {
  Rar5BitWriter bw;
  PutRar5PreLengths(bw);
  // Assign 1-bit codes to symbol 65 (0) and symbol 257 (1, repeat last match).
  PutRar5ZeroLengths(bw, 65);
  bw.Put(1, 4);
  PutRar5ZeroLengths(bw, 191);
  bw.Put(1, 4);
  PutRar5ZeroLengths(bw, 172);
  for (size_t i = 0; i < repeat_count; ++i) {
    bw.Put(1, 1);
  }
  std::vector<uint8_t> block = FinalizeRar5Block(bw, last_block, declared_size);
  out.insert(out.end(), block.begin(), block.end());
}

std::vector<uint8_t> BuildRar5InvalidTableBlock() {
  constexpr uint32_t kRar5PreCodeRepeatPrev = 28;
  Rar5BitWriter bw;
  PutRar5PreLengths(bw);
  // Emit symbol 16 ("repeat previous length") at table index 0 so ReadTables()
  // rejects the table header. Pad past 1024 bytes so Unpack5MT() processes the
  // block in its initial read pass.
  bw.Put(kRar5PreCodeRepeatPrev, 5);
  bw.Put(0, 3);
  for (size_t i = 0; i < kRar5BlockPaddingBytes; ++i) {
    bw.Put(0, 8);
  }
  return FinalizeRar5Block(bw, /*last_block=*/true);
}

std::vector<uint8_t> BuildRar5TruncatedHeaderBlock() {
  // Emit a valid 141-byte literals Huffman table with a smaller declared block
  // size (10 bytes) so ReadTables() succeeds and UnpackDecode() hits
  // `D.Inp.InAddr > D.BlockHeader.HeaderSize + D.BlockHeader.BlockSize`.
  // Append padding bytes after the block so Unpack5MT() schedules it in-pass.
  std::vector<uint8_t> block;
  AppendRar5LiteralsBlock(block, /*literals=*/{}, /*last_block=*/true,
                          /*declared_size=*/10);
  block.insert(block.end(), kRar5BlockPaddingBytes, 0);
  return block;
}

std::vector<uint8_t> BuildRar5MultiPassArchive(
    std::string_view entry_name,
    base::span<const uint8_t> tail_block) {
  // Exceed MaxUserThreads * UNP_BLOCKS_PER_THREAD (8 * 2 = 16) blocks within
  // one entry so Unpack5MT() starts a subsequent pass and reuses a previously
  // decoded slot without an entry-start reset.
  constexpr size_t kPrefixBlockCount = 16;
  constexpr uint8_t kLiteralByte = 'A';
  std::vector<uint8_t> packed;
  for (size_t i = 0; i < kPrefixBlockCount; ++i) {
    AppendRar5LiteralsBlock(packed, base::span_from_ref(kLiteralByte),
                            /*last_block=*/false);
  }
  packed.insert(packed.end(), tail_block.begin(), tail_block.end());

  std::vector<uint8_t> archive = StartRar5Archive();
  AppendRar5FileEntry(archive, entry_name, packed, /*unp_size=*/64);
  FinishRar5Archive(archive);
  return archive;
}

TEST_F(SandboxedRarAnalyzerTest, AnalyzeRar5IncompleteBlockAndInvalidTable) {
  std::vector<uint8_t> archive = StartRar5Archive();

  // Entry 1: Multi-block RAR5 file where block 1 decodes 0x6000 repeat items
  // concurrently alongside block 0, growing thread slot 1's decoded item
  // buffer past the initial 0x4100 capacity.
  const auto kPrefixA = base::byte_span_from_cstring("AAAA");
  std::vector<uint8_t> entry1_packed;
  AppendRar5LiteralsBlock(entry1_packed, kPrefixA, /*last_block=*/false);
  AppendRar5RepeatsBlock(entry1_packed, 0x6000, /*last_block=*/true);
  AppendRar5FileEntry(archive, "first.exe", entry1_packed, kPrefixA.size());

  // Entry 2: Small literal block in slot 0 followed by an incomplete large
  // block (declared size > 0x20000) in slot 1, causing Unpack5MT() to move
  // slot 1's state into slot 0 while preserving slot 0's smaller buffer.
  const auto kPrefixB = base::byte_span_from_cstring("BBBB");
  std::vector<uint8_t> entry2_packed;
  AppendRar5LiteralsBlock(entry2_packed, kPrefixB, /*last_block=*/false);
  AppendRar5RepeatsBlock(entry2_packed, 16000, /*last_block=*/false,
                         /*declared_size=*/0x20100);
  AppendRar5FileEntry(archive, "incomplete.bin", entry2_packed,
                      kPrefixB.size());

  // Entry 3: Block with an invalid Huffman table at index 0. ReadTables()
  // fails, so zero bytes must be unpacked without reading stale or
  // out-of-bounds decoded items.
  std::vector<uint8_t> entry3_packed = BuildRar5InvalidTableBlock();
  AppendRar5FileEntry(archive, "invalid_table.exe", entry3_packed, 64);

  // Entry 4: Valid multi-block executable entry after the damaged entry to
  // verify that subsequent entries still unpack accurately across threads.
  std::vector<uint8_t> entry4_part1(1500, 'M');
  std::vector<uint8_t> entry4_part2(1500, 'Z');
  std::vector<uint8_t> entry4_expected = entry4_part1;
  entry4_expected.insert(entry4_expected.end(), entry4_part2.begin(),
                         entry4_part2.end());
  std::vector<uint8_t> entry4_packed;
  AppendRar5LiteralsBlock(entry4_packed, entry4_part1, /*last_block=*/false);
  AppendRar5LiteralsBlock(entry4_packed, entry4_part2, /*last_block=*/true);
  AppendRar5FileEntry(archive, "sample.exe", entry4_packed,
                      entry4_expected.size());

  FinishRar5Archive(archive);

  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath archive_path = temp_dir.GetPath().AppendASCII("sample.rar");
  ASSERT_TRUE(base::WriteFile(archive_path, archive));

  safe_browsing::ArchiveAnalyzerResults results;
  AnalyzeFile(archive_path, &results);

  ASSERT_TRUE(results.success);
  EXPECT_TRUE(results.has_executable);
  ASSERT_EQ(results.archived_binary.size(), 4);

  EXPECT_EQ(results.archived_binary[0].file_path(), "first.exe");
  EXPECT_EQ(results.archived_binary[0].length(),
            static_cast<int64_t>(kPrefixA.size()));
  EXPECT_EQ(base::as_byte_span(results.archived_binary[0].digests().sha256()),
            crypto::hash::Sha256(kPrefixA));

  EXPECT_EQ(results.archived_binary[1].file_path(), "incomplete.bin");
  EXPECT_EQ(results.archived_binary[1].length(),
            static_cast<int64_t>(kPrefixB.size()));
  EXPECT_EQ(base::as_byte_span(results.archived_binary[1].digests().sha256()),
            crypto::hash::Sha256(kPrefixB));

  EXPECT_EQ(results.archived_binary[2].file_path(), "invalid_table.exe");
  EXPECT_TRUE(results.archived_binary[2].is_executable());
  EXPECT_EQ(results.archived_binary[2].length(), 0);

  EXPECT_EQ(results.archived_binary[3].file_path(), "sample.exe");
  EXPECT_TRUE(results.archived_binary[3].is_executable());
  EXPECT_EQ(results.archived_binary[3].length(),
            static_cast<int64_t>(entry4_expected.size()));
  EXPECT_EQ(base::as_byte_span(results.archived_binary[3].digests().sha256()),
            crypto::hash::Sha256(entry4_expected));
}

TEST_F(SandboxedRarAnalyzerTest,
       AnalyzeRar5MultiPassInvalidTableDoesNotReplayStaleData) {
  // 17th block triggers !ReadTables() early return in UnpackDecode().
  std::vector<uint8_t> archive = BuildRar5MultiPassArchive(
      "multipass_invalid_table.exe", BuildRar5InvalidTableBlock());

  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath archive_path = temp_dir.GetPath().AppendASCII("sample.rar");
  ASSERT_TRUE(base::WriteFile(archive_path, archive));

  safe_browsing::ArchiveAnalyzerResults results;
  AnalyzeFile(archive_path, &results);

  std::array<uint8_t, 16> expected;
  expected.fill('A');

  ASSERT_TRUE(results.success);
  EXPECT_TRUE(results.has_executable);
  ASSERT_EQ(results.archived_binary.size(), 1);
  EXPECT_EQ(results.archived_binary[0].file_path(),
            "multipass_invalid_table.exe");
  EXPECT_TRUE(results.archived_binary[0].is_executable());
  EXPECT_EQ(results.archived_binary[0].length(), 16);
  EXPECT_EQ(base::as_byte_span(results.archived_binary[0].digests().sha256()),
            crypto::hash::Sha256(base::as_byte_span(expected)));
}

TEST_F(SandboxedRarAnalyzerTest,
       AnalyzeRar5MultiPassTruncatedBlockHeaderDoesNotReplayStaleData) {
  // 17th block triggers D.Inp.InAddr > D.BlockHeader.HeaderSize +
  // D.BlockHeader.BlockSize early return in UnpackDecode().
  std::vector<uint8_t> archive = BuildRar5MultiPassArchive(
      "multipass_short_block.exe", BuildRar5TruncatedHeaderBlock());

  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath archive_path = temp_dir.GetPath().AppendASCII("sample.rar");
  ASSERT_TRUE(base::WriteFile(archive_path, archive));

  safe_browsing::ArchiveAnalyzerResults results;
  AnalyzeFile(archive_path, &results);

  std::array<uint8_t, 16> expected;
  expected.fill('A');

  ASSERT_TRUE(results.success);
  EXPECT_TRUE(results.has_executable);
  ASSERT_EQ(results.archived_binary.size(), 1);
  EXPECT_EQ(results.archived_binary[0].file_path(),
            "multipass_short_block.exe");
  EXPECT_TRUE(results.archived_binary[0].is_executable());
  EXPECT_EQ(results.archived_binary[0].length(), 16);
  EXPECT_EQ(base::as_byte_span(results.archived_binary[0].digests().sha256()),
            crypto::hash::Sha256(base::as_byte_span(expected)));
}

TEST_F(SandboxedRarAnalyzerTest,
       NestedSevenZipFailedDuringIterationPreservesError) {
  base::FilePath src_test_data_root;
  ASSERT_TRUE(base::PathService::Get(base::DIR_SRC_TEST_DATA_ROOT,
                                     &src_test_data_root));
  std::string seven_zip_bytes;
  ASSERT_TRUE(base::ReadFileToString(
      src_test_data_root.AppendASCII(
          "third_party/lzma_sdk/google/test_data/unsupported_coder_chain.7z"),
      &seven_zip_bytes));
  std::vector<uint8_t> outer_rar = StartRar5Archive();
  AppendRar5StoredFileEntry(outer_rar, "nested.7z",
                            base::as_byte_span(seven_zip_bytes));
  AppendRar5StoredFileEntry(outer_rar, "benign.txt",
                            base::as_byte_span(std::string_view("ok")));
  FinishRar5Archive(outer_rar);

  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath outer_path = temp_dir.GetPath().AppendASCII("outer.rar");
  ASSERT_TRUE(base::WriteFile(outer_path, outer_rar));

  safe_browsing::ArchiveAnalyzerResults results;
  AnalyzeFile(outer_path, &results);

  EXPECT_FALSE(results.success);
  EXPECT_EQ(results.analysis_result,
            safe_browsing::ArchiveAnalysisResult::kFailedDuringIteration);
  EXPECT_TRUE(results.has_archive);
  EXPECT_THAT(
      results.archived_archive_filenames,
      testing::ElementsAre(base::FilePath(FILE_PATH_LITERAL("nested.7z"))));
}

}  // namespace
}  // namespace safe_browsing
