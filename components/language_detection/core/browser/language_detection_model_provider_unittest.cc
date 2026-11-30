// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/language_detection/core/browser/language_detection_model_provider.h"

#include "base/files/file.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/run_loop.h"
#include "base/test/task_environment.h"
#include "build/build_config.h"
#include "components/language_detection/testing/language_detection_test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace language_detection {

class LanguageDetectionModelProviderTest : public testing::Test {
 protected:
  base::test::TaskEnvironment environment_;
};

TEST_F(LanguageDetectionModelProviderTest, NoModelSet) {
  LanguageDetectionModelProvider provider(
      environment_.GetMainThreadTaskRunner());
  EXPECT_FALSE(provider.HasValidModelFile());
}

TEST_F(LanguageDetectionModelProviderTest, SetModelAndUnload) {
  base::RunLoop run_loop;
  LanguageDetectionModelProvider provider(
      environment_.GetMainThreadTaskRunner());
  ASSERT_FALSE(provider.HasValidModelFile());
  provider.GetLanguageDetectionModelFile(base::BindOnce(
      [](base::RepeatingClosure quit_closure, base::File model_file) {
        EXPECT_TRUE(model_file.IsValid());
        quit_closure.Run();
      },
      run_loop.QuitClosure()));
  provider.ReplaceModelFile(GetValidModelFilePath());
  run_loop.Run();
  ASSERT_TRUE(provider.HasValidModelFile());
  provider.UnloadModelFile();
  ASSERT_FALSE(provider.HasValidModelFile());
}

namespace {

// Calls `ReplaceModelFile(path)` and returns whether the file handed to a
// model requester is valid.
bool LoadAndGetModelFileValidity(LanguageDetectionModelProvider& provider,
                                 const base::FilePath& path) {
  base::RunLoop run_loop;
  bool is_valid = false;
  provider.GetLanguageDetectionModelFile(base::BindOnce(
      [](base::OnceClosure quit_closure, bool* is_valid,
         base::File model_file) {
        *is_valid = model_file.IsValid();
        std::move(quit_closure).Run();
      },
      run_loop.QuitClosure(), &is_valid));
  provider.ReplaceModelFile(path);
  run_loop.Run();
  return is_valid;
}

}  // namespace

#if BUILDFLAG(IS_POSIX)
// Regression test for https://issues.chromium.org/581320811: a model path that
// is a symbolic link must not be followed, otherwise the browser would hand
// renderers a descriptor for an arbitrary file.
TEST_F(LanguageDetectionModelProviderTest, SymlinkedModelFileIsRejected) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  const base::FilePath secret = temp_dir.GetPath().AppendASCII("secret");
  ASSERT_TRUE(base::WriteFile(secret, "secret"));
  const base::FilePath link = temp_dir.GetPath().AppendASCII("model.tflite");
  ASSERT_TRUE(base::CreateSymbolicLink(secret, link));

  LanguageDetectionModelProvider provider(
      environment_.GetMainThreadTaskRunner());
  EXPECT_FALSE(LoadAndGetModelFileValidity(provider, link));
  EXPECT_FALSE(provider.HasValidModelFile());
}

// A symbolic link pointing at a genuine model must be rejected as well.
TEST_F(LanguageDetectionModelProviderTest, SymlinkToValidModelIsRejected) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  const base::FilePath link = temp_dir.GetPath().AppendASCII("model.tflite");
  ASSERT_TRUE(base::CreateSymbolicLink(GetValidModelFilePath(), link));

  LanguageDetectionModelProvider provider(
      environment_.GetMainThreadTaskRunner());
  EXPECT_FALSE(LoadAndGetModelFileValidity(provider, link));
  EXPECT_FALSE(provider.HasValidModelFile());
}
#endif  // BUILDFLAG(IS_POSIX)

TEST_F(LanguageDetectionModelProviderTest, DirectoryModelPathIsRejected) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());

  LanguageDetectionModelProvider provider(
      environment_.GetMainThreadTaskRunner());
  EXPECT_FALSE(LoadAndGetModelFileValidity(provider, temp_dir.GetPath()));
  EXPECT_FALSE(provider.HasValidModelFile());
}

}  // namespace language_detection
