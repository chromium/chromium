// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_EXTENSIONS_EXTENSION_TEST_RESOURCES_H_
#define CHROME_BROWSER_EXTENSIONS_EXTENSION_TEST_RESOURCES_H_

namespace base {
class FilePath;
}  // namespace base

namespace extensions {

// Resolves a request from an extension page for "_test_resources/<path>" by
// rewriting `directory_path` and `relative_path` so that the file is served
// from outside the extension:
// - First from `test_dir_root`.
// - If it isn't there, from the matching directory under `gen_root`, then from
//   that directory's tsc/ subdirectory, so TypeScript tests can be requested
//   by the name of their compiled .js file.
//
// `src_root` and `gen_root` are the source tree and build output roots. If
// `test_dir_root` isn't inside `src_root` (e.g. a TestExtensionDir temp
// directory), or has ".." components, only `test_dir_root` itself is searched.
// `directory_path` and `relative_path` must be non-null. Requests outside
// "_test_resources/" and files that aren't found are left unchanged, so missing
// files fail as missing extension resources.
void ResolveExtensionTestResource(const base::FilePath& src_root,
                                  const base::FilePath& gen_root,
                                  const base::FilePath& test_dir_root,
                                  base::FilePath* directory_path,
                                  base::FilePath* relative_path);

// Like ResolveExtensionTestResource(), but also maps Mocha and its adapter
// under "_test_resources/mocha/" from `src_root` and `gen_root`.
// `directory_path` and `relative_path` must be non-null.
void ResolveMochaTestResource(const base::FilePath& src_root,
                              const base::FilePath& gen_root,
                              const base::FilePath& test_dir_root,
                              base::FilePath* directory_path,
                              base::FilePath* relative_path);

}  // namespace extensions

#endif  // CHROME_BROWSER_EXTENSIONS_EXTENSION_TEST_RESOURCES_H_
