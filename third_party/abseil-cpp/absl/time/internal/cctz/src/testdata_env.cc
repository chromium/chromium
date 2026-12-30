// Copyright 2026 Google Inc. All Rights Reserved.
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//   https://www.apache.org/licenses/LICENSE-2.0
//
//   Unless required by applicable law or agreed to in writing, software
//   distributed under the License is distributed on an "AS IS" BASIS,
//   WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
//   See the License for the specific language governing permissions and
//   limitations under the License.

// Initializes environment variables (such as TZDIR) before main() when running
// under Bazel/Blaze test runners so that tests hermetically load data from the
// repository's testdata/<tree> runfiles rather than host system paths.

#include <cstdlib>
#include <fstream>
#include <string>

#include "absl/base/config.h"

#if !defined(_WIN32)
#include <stdlib.h>
#endif

#include "absl/time/internal/cctz/include/cctz/time_zone.h"
#include "absl/time/internal/cctz/src/time_zone_impl.h"

namespace absl {
ABSL_NAMESPACE_BEGIN
namespace time_internal {
namespace cctz {

namespace {

bool GetEnv(const char* name, std::string* out) {
#if defined(_MSC_VER)
  char* val = nullptr;
  if (_dupenv_s(&val, nullptr, name) != 0 || val == nullptr) return false;
  if (out != nullptr) *out = val;
  std::free(val);
  return true;
#else
  const char* val = std::getenv(name);
  if (val == nullptr) return false;
  if (out != nullptr) *out = val;
  return true;
#endif
}

void SetEnvIfAbsent(const char* name, const std::string& value) {
#if defined(_WIN32)
  // _putenv_s unconditionally overwrites, so preserve any existing value
  // (e.g., from `bazel test --test_env=VAR=...`).
  if (GetEnv(name, nullptr)) return;
  (void)_putenv_s(name, value.c_str());
#else
  (void)setenv(name, value.c_str(), 0);
#endif
}

// Sets `env_var` to the runtime path of `testdata_subdir` (e.g.
// "testdata/zoneinfo") if `env_var` is not already set.
void InitTestdataEnv(const char* env_var, const std::string& testdata_subdir) {
  // Bazel sets TEST_SRCDIR to the root of the runfiles tree for `bazel test`.
  std::string srcdir;
  if (!GetEnv("TEST_SRCDIR", &srcdir) || srcdir.empty()) return;

  // Bazel sets TEST_WORKSPACE to the workspace directory name under
  // TEST_SRCDIR (e.g., "_main" with Bzlmod). Internal Blaze does not set
  // TEST_WORKSPACE, but starts tests with the working directory at the
  // workspace root inside TEST_SRCDIR, where a relative path works directly.
  std::string workspace;
  GetEnv("TEST_WORKSPACE", &workspace);

  std::string resolved_dir;
  std::string manifest_only;
  if (GetEnv("RUNFILES_MANIFEST_ONLY", &manifest_only) &&
      manifest_only == "1") {
    // On Windows, Bazel disables runfiles symlink trees by default and instead
    // sets RUNFILES_MANIFEST_ONLY=1 and RUNFILES_MANIFEST_FILE, which maps
    // space-delimited "<workspace>/<path> <real_path>" entries. Match any file
    // (or directory) entry under "<workspace>/<testdata_subdir>" and strip the
    // relative subpath from "<real_path>" to obtain the directory path.
    std::string manifest_path;
    if (workspace.empty() ||
        !GetEnv("RUNFILES_MANIFEST_FILE", &manifest_path)) {
      return;
    }
    const std::string dir_prefix = workspace + "/" + testdata_subdir;
    std::ifstream manifest(manifest_path);
    for (std::string line; std::getline(manifest, line);) {
      // Strip trailing CR from CRLF Windows line endings.
      if (!line.empty() && line.back() == '\r') line.pop_back();
      // Skip entries outside "<workspace>/<testdata_subdir>".
      if (line.compare(0, dir_prefix.size(), dir_prefix) != 0 ||
          line.size() <= dir_prefix.size()) {
        continue;
      }
      if (line[dir_prefix.size()] == ' ') {
        // Direct directory entry: "<dir_prefix> <real_dir>".
        resolved_dir = line.substr(dir_prefix.size() + 1);
        if (!resolved_dir.empty()) break;
      } else if (line[dir_prefix.size()] == '/') {
        // File entry "<dir_prefix>/<rel> <real_dir>/<rel>": strip "/<rel>".
        const std::string::size_type space =
            line.find(' ', dir_prefix.size() + 1);
        if (space == std::string::npos) continue;
        const std::string suffix =
            line.substr(dir_prefix.size(), space - dir_prefix.size());
        const std::string target = line.substr(space + 1);
        if (target.size() > suffix.size() &&
            target.compare(target.size() - suffix.size(), suffix.size(),
                           suffix) == 0) {
          resolved_dir = target.substr(0, target.size() - suffix.size());
          break;
        }
      }
    }
  } else {
    resolved_dir = workspace.empty()
                       ? testdata_subdir
                       : srcdir + "/" + workspace + "/" + testdata_subdir;
  }

  if (!resolved_dir.empty()) {
    SetEnvIfAbsent(env_var, resolved_dir);
  }
}

struct TestdataEnvInitializer {
  TestdataEnvInitializer() {
    // Map environment variables to their runfiles subdirectories.
    const struct {
      const char* env_var;
      const char* testdata_subdir;
    } mappings[] = {
        {"TZDIR", "absl/time/internal/cctz/testdata/zoneinfo"},
    };
    for (const auto& m : mappings) {
      InitTestdataEnv(m.env_var, m.testdata_subdir);
    }
    // Clear any time zones that may have been loaded and cached by an earlier
    // global initializer before TZDIR was set.
    time_zone::Impl::ClearTimeZoneMapTestOnly();
  }
} testdata_env_initializer;

}  // namespace

}  // namespace cctz
}  // namespace time_internal
ABSL_NAMESPACE_END
}  // namespace absl
