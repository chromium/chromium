// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/examples/examples_main.h"

#include <dlfcn.h>
#include <errno.h>
#include <libgen.h>
#include <mach-o/dyld.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <iostream>
#include <string>

#define VIEWS_EXAMPLES_NAME "Views Examples"

int main(int argc, char** argv) {
  uint32_t exec_path_size = 0;
  int rv = _NSGetExecutablePath(nullptr, &exec_path_size);
  if (rv != -1) {
    std::cerr << "_NSGetExecutablePath: get length failed\n";
    abort();
  }

  std::string exec_path(exec_path_size, '\0');
  rv = _NSGetExecutablePath(exec_path.data(), &exec_path_size);
  if (rv != 0) {
    std::cerr << "_NSGetExecutablePath: get path failed\n";
    abort();
  }

  // Slice off the last part of the main executable path, and append the
  // version framework information.
  const char* parent_dir = dirname(exec_path.data());
  if (!parent_dir) {
    std::cerr << "dirname " << exec_path.c_str() << ": " << strerror(errno)
              << '\n';
    abort();
  }

  const std::string framework_path = std::string(parent_dir) +
                                     "/../Frameworks/" VIEWS_EXAMPLES_NAME
                                     " Framework.framework/" VIEWS_EXAMPLES_NAME
                                     " Framework";

  void* library =
      dlopen(framework_path.c_str(), RTLD_LAZY | RTLD_LOCAL | RTLD_FIRST);
  if (!library) {
    const char* error = dlerror();
    std::cerr << "dlopen " << framework_path << ": "
              << (error ? error : "unknown error") << '\n';
    abort();
  }

  auto* views_examples_main = reinterpret_cast<decltype(ViewsExamplesMain)*>(
      dlsym(library, "ViewsExamplesMain"));
  if (!views_examples_main) {
    const char* error = dlerror();
    std::cerr << "dlsym main: " << (error ? error : "unknown error") << '\n';
    abort();
  }
  rv = views_examples_main(argc, argv);

  // Don't return from main to avoid the apparent removal of main from
  // stack backtraces under tail call optimization.
  exit(rv);
}
