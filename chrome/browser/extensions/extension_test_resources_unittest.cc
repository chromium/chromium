// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/extensions/extension_test_resources.h"

#include <string_view>

#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace extensions {

namespace {

// Converts a path written with '/' separators to a FilePath.
base::FilePath Path(std::string_view path) {
  return base::FilePath::FromASCII(path).NormalizePathSeparators();
}

class ExtensionTestResourcesTest : public testing::Test {
 protected:
  void SetUp() override {
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
    src_root_ = temp_dir_.GetPath().AppendASCII("src");
    gen_root_ = temp_dir_.GetPath().AppendASCII("gen");
    test_dir_ = src_root_.AppendASCII("test_dir");
    gen_test_dir_ = gen_root_.AppendASCII("test_dir");
    tsc_test_dir_ = gen_test_dir_.AppendASCII("tsc");
  }

  // Creates an empty file at `path`, along with its parent directories.
  void CreateFile(const base::FilePath& path) {
    ASSERT_TRUE(base::CreateDirectory(path.DirName()));
    ASSERT_TRUE(base::WriteFile(path, ""));
  }

  // Returns the file that a request for `request` would be served from by
  // ResolveExtensionTestResource(), given that the extension lives in
  // `kExtensionDir`.
  base::FilePath Resolve(std::string_view request,
                         const base::FilePath& test_dir_root) {
    base::FilePath directory_path = Path(kExtensionDir);
    base::FilePath relative_path = Path(request);
    ResolveExtensionTestResource(src_root_, gen_root_, test_dir_root,
                                 &directory_path, &relative_path);
    return directory_path.Append(relative_path);
  }
  base::FilePath Resolve(std::string_view request) {
    return Resolve(request, test_dir_);
  }

  // Same as Resolve(), but through ResolveMochaTestResource().
  base::FilePath ResolveMocha(std::string_view request) {
    base::FilePath directory_path = Path(kExtensionDir);
    base::FilePath relative_path = Path(request);
    ResolveMochaTestResource(src_root_, gen_root_, test_dir_, &directory_path,
                             &relative_path);
    return directory_path.Append(relative_path);
  }

  static constexpr char kExtensionDir[] = "extension_dir";

  base::ScopedTempDir temp_dir_;
  base::FilePath src_root_;
  base::FilePath gen_root_;
  base::FilePath test_dir_;
  base::FilePath gen_test_dir_;
  base::FilePath tsc_test_dir_;
};

TEST_F(ExtensionTestResourcesTest, LeavesOtherRequestsUnchanged) {
  CreateFile(test_dir_.AppendASCII("page.html"));

  EXPECT_EQ(Path("extension_dir/page.html"), Resolve("page.html"));
  EXPECT_EQ(Path("extension_dir/page.html"), ResolveMocha("page.html"));
}

TEST_F(ExtensionTestResourcesTest, MapsMochaFilesOnlyForMochaResolver) {
  EXPECT_EQ(Path("extension_dir/_test_resources/mocha/mocha.js"),
            Resolve("_test_resources/mocha/mocha.js"));
  EXPECT_EQ(
      src_root_.Append(Path("third_party/node/node_modules/mocha/mocha.js")),
      ResolveMocha("_test_resources/mocha/mocha.js"));
  EXPECT_EQ(gen_root_.Append(
                Path("chrome/test/data/webui/tsc/mocha_adapter_simple.js")),
            ResolveMocha("_test_resources/mocha/mocha_adapter_simple.js"));
}

TEST_F(ExtensionTestResourcesTest, ServesFilesFromTestDir) {
  CreateFile(test_dir_.AppendASCII("test.js"));
  CreateFile(test_dir_.Append(Path("nested/helper.js")));

  EXPECT_EQ(test_dir_.AppendASCII("test.js"),
            Resolve("_test_resources/test.js"));
  EXPECT_EQ(test_dir_.Append(Path("nested/helper.js")),
            Resolve("_test_resources/nested/helper.js"));
  EXPECT_EQ(test_dir_.AppendASCII("test.js"),
            ResolveMocha("_test_resources/test.js"));
}

TEST_F(ExtensionTestResourcesTest, FallsBackToGenDirThenTscDir) {
  CreateFile(gen_test_dir_.AppendASCII("generated.js"));
  CreateFile(tsc_test_dir_.AppendASCII("compiled.js"));

  EXPECT_EQ(gen_test_dir_.AppendASCII("generated.js"),
            Resolve("_test_resources/generated.js"));
  EXPECT_EQ(tsc_test_dir_.AppendASCII("compiled.js"),
            Resolve("_test_resources/compiled.js"));
}

TEST_F(ExtensionTestResourcesTest, PrefersTestDirThenGenDirThenTscDir) {
  CreateFile(test_dir_.AppendASCII("everywhere.js"));
  CreateFile(gen_test_dir_.AppendASCII("everywhere.js"));
  CreateFile(tsc_test_dir_.AppendASCII("everywhere.js"));
  CreateFile(gen_test_dir_.AppendASCII("gen_and_tsc.js"));
  CreateFile(tsc_test_dir_.AppendASCII("gen_and_tsc.js"));

  EXPECT_EQ(test_dir_.AppendASCII("everywhere.js"),
            Resolve("_test_resources/everywhere.js"));
  EXPECT_EQ(gen_test_dir_.AppendASCII("gen_and_tsc.js"),
            Resolve("_test_resources/gen_and_tsc.js"));
}

TEST_F(ExtensionTestResourcesTest, LeavesMissingFilesUnchanged) {
  EXPECT_EQ(Path("extension_dir/_test_resources/missing.js"),
            Resolve("_test_resources/missing.js"));
  EXPECT_EQ(Path("extension_dir/_test_resources/missing.js"),
            ResolveMocha("_test_resources/missing.js"));
}

// A test directory outside the source tree has no matching build output
// directory, so the build output root itself must not be searched.
TEST_F(ExtensionTestResourcesTest, OnlySearchesTestDirOutsideSourceTree) {
  const base::FilePath outside_dir = temp_dir_.GetPath().AppendASCII("outside");
  CreateFile(outside_dir.AppendASCII("test.js"));
  CreateFile(gen_root_.AppendASCII("generated.js"));

  EXPECT_EQ(outside_dir.AppendASCII("test.js"),
            Resolve("_test_resources/test.js", outside_dir));
  EXPECT_EQ(Path("extension_dir/_test_resources/generated.js"),
            Resolve("_test_resources/generated.js", outside_dir));
}

// A test directory that is only inside the source tree because of ".." gets
// the same treatment, so its build output directory can't escape `gen_root`.
TEST_F(ExtensionTestResourcesTest, OnlySearchesTestDirWithParentReference) {
  // Put the roots at different depths, so that "<src>/../x" and "<gen>/../x"
  // are different directories. The roots must exist for ".." to resolve.
  const base::FilePath src_root = temp_dir_.GetPath().Append(Path("a/src"));
  const base::FilePath gen_root = temp_dir_.GetPath().Append(Path("b/gen"));
  ASSERT_TRUE(base::CreateDirectory(src_root));
  ASSERT_TRUE(base::CreateDirectory(gen_root));
  CreateFile(temp_dir_.GetPath().Append(Path("a/x/test.js")));
  CreateFile(temp_dir_.GetPath().Append(Path("b/x/generated.js")));

  const base::FilePath test_dir_root = src_root.Append(Path("../x"));

  base::FilePath directory_path = Path(kExtensionDir);
  base::FilePath relative_path = Path("_test_resources/test.js");
  ResolveExtensionTestResource(src_root, gen_root, test_dir_root,
                               &directory_path, &relative_path);
  EXPECT_EQ(test_dir_root.AppendASCII("test.js"),
            directory_path.Append(relative_path));

  directory_path = Path(kExtensionDir);
  relative_path = Path("_test_resources/generated.js");
  ResolveExtensionTestResource(src_root, gen_root, test_dir_root,
                               &directory_path, &relative_path);
  EXPECT_EQ(Path("extension_dir/_test_resources/generated.js"),
            directory_path.Append(relative_path));
}

}  // namespace

}  // namespace extensions
