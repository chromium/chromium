// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/extensions/extension_test_resources.h"

#include <array>
#include <vector>

#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/threading/thread_restrictions.h"

namespace extensions {

namespace {

// The directory that a mapped file's path is relative to.
enum class MappingRoot {
  kSourceTree,
  kBuildOutput,
};

// A file served under "_test_resources/" from outside the test's directory.
struct TestResourceMapping {
  // The path requested by the test, relative to "_test_resources/".
  const char* request_path;
  MappingRoot root;
  // The path of the file, relative to `root`.
  const char* target_path;
};

// Each file here must also be in `data` of
// //chrome/browser/extensions:extension_mocha_browser_test, or bots won't have
// it.
constexpr auto kTestResourceMappings = std::to_array<TestResourceMapping>({
    {"mocha/mocha.js", MappingRoot::kSourceTree,
     "third_party/node/node_modules/mocha/mocha.js"},
    {"mocha/mocha_adapter_simple.js", MappingRoot::kBuildOutput,
     "chrome/test/data/webui/tsc/mocha_adapter_simple.js"},
});

}  // namespace

void ResolveExtensionTestResource(const base::FilePath& src_root,
                                  const base::FilePath& gen_root,
                                  const base::FilePath& test_dir_root,
                                  base::FilePath* directory_path,
                                  base::FilePath* relative_path) {
  base::FilePath request_path;
  if (!base::FilePath(FILE_PATH_LITERAL("_test_resources"))
           .AppendRelativePath(*relative_path, &request_path)) {
    return;
  }

  std::vector<base::FilePath> candidate_dirs = {test_dir_root};
  base::FilePath test_dir_relative_path;
  // AppendRelativePath() doesn't resolve "..", so a `test_dir_root` with ".."
  // could map to a directory outside `gen_root`.
  if (!test_dir_root.ReferencesParent() &&
      src_root.AppendRelativePath(test_dir_root, &test_dir_relative_path)) {
    const base::FilePath test_dir_gen_root =
        gen_root.Append(test_dir_relative_path);
    candidate_dirs.push_back(test_dir_gen_root);
    candidate_dirs.push_back(
        test_dir_gen_root.Append(FILE_PATH_LITERAL("tsc")));
  }

  base::ScopedAllowBlockingForTesting allow_blocking;
  for (const base::FilePath& candidate_dir : candidate_dirs) {
    if (base::PathExists(candidate_dir.Append(request_path))) {
      *directory_path = candidate_dir;
      *relative_path = request_path;
      return;
    }
  }
}

void ResolveMochaTestResource(const base::FilePath& src_root,
                              const base::FilePath& gen_root,
                              const base::FilePath& test_dir_root,
                              base::FilePath* directory_path,
                              base::FilePath* relative_path) {
  base::FilePath request_path;
  if (!base::FilePath(FILE_PATH_LITERAL("_test_resources"))
           .AppendRelativePath(*relative_path, &request_path)) {
    return;
  }

  for (const TestResourceMapping& mapping : kTestResourceMappings) {
    if (request_path != base::FilePath::FromASCII(mapping.request_path)
                            .NormalizePathSeparators()) {
      continue;
    }
    *directory_path =
        mapping.root == MappingRoot::kSourceTree ? src_root : gen_root;
    *relative_path = base::FilePath::FromASCII(mapping.target_path)
                         .NormalizePathSeparators();
    return;
  }

  ResolveExtensionTestResource(src_root, gen_root, test_dir_root,
                               directory_path, relative_path);
}

}  // namespace extensions
