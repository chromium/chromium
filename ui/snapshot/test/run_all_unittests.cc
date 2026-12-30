// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/functional/bind.h"
#include "base/test/launcher/unit_test_launcher.h"
#include "base/test/test_suite.h"
#include "build/build_config.h"
#include "mojo/core/embedder/embedder.h"
#include "ui/compositor/test/test_suite.h"

int main(int argc, char** argv) {
  mojo::core::Init();

#if defined(USE_AURA)
  ui::test::CompositorTestSuite test_suite(argc, argv);

  return base::LaunchUnitTests(
      argc, argv,
      base::BindOnce(&ui::test::CompositorTestSuite::Run,
                     base::Unretained(&test_suite)));
#elif BUILDFLAG(IS_MAC)
  base::TestSuite test_suite(argc, argv);
  // Run serially on macOS to work around FB26184222
  // (https://crbug.com/601761682): replayd's
  // `+[RPConnectionManager uniqueClientIdentifierWithPID:]` identifies
  // non-bundled executables by executable path without including the PID.
  // Running multiple `snapshot_unittests` processes concurrently (e.g. under
  // `--gtest_repeat`) causes them to collide on a single `RPClient` in
  // replayd, triggering an XPC disconnect/reconnect storm, timeouts, and
  // spurious Screen Recording TCC prompts.
  return base::LaunchUnitTestsSerially(
      argc, argv,
      base::BindOnce(&base::TestSuite::Run, base::Unretained(&test_suite)));
#else
  base::TestSuite test_suite(argc, argv);
  return base::LaunchUnitTests(
      argc, argv,
      base::BindOnce(&base::TestSuite::Run, base::Unretained(&test_suite)));
#endif
}
