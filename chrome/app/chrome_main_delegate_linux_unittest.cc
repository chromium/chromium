// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/app/chrome_main_delegate.h"

#include <unistd.h>

#include <string>

#include "base/files/file.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/process/launch.h"
#include "base/process/process.h"
#include "base/test/multiprocess_test.h"
#include "base/test/scoped_command_line.h"
#include "base/test/test_timeouts.h"
#include "chrome/common/chrome_switches.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "testing/multiprocess_func_list.h"

namespace {

class TestChromeMainDelegate : public ChromeMainDelegate {
 public:
  using ChromeMainDelegate::BasicStartupComplete;
};

MULTIPROCESS_TEST_MAIN(HelpWithoutManChild) {
  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->AppendSwitch(switches::kHelp);
  TestChromeMainDelegate delegate;
  return delegate.BasicStartupComplete().value_or(-1);
}

// --help execs man. When that fails, a usage message should be printed and the
// process should exit successfully instead of crashing.
TEST(ChromeMainDelegateLinuxTest, HelpWithoutMan) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  const base::FilePath empty_path = temp_dir.GetPath().Append("empty");
  ASSERT_TRUE(base::CreateDirectory(empty_path));
  const base::FilePath stdout_path = temp_dir.GetPath().Append("stdout.txt");
  base::File stdout_file(stdout_path,
                         base::File::FLAG_CREATE | base::File::FLAG_WRITE);
  ASSERT_TRUE(stdout_file.IsValid());

  base::LaunchOptions options;
  options.environment["PATH"] = empty_path.value();
  options.environment["CHROME_WRAPPER"] = "";
  options.fds_to_remap.emplace_back(stdout_file.GetPlatformFile(),
                                    STDOUT_FILENO);

  base::Process child = base::SpawnMultiProcessTestChild(
      "HelpWithoutManChild", base::GetMultiProcessTestChildBaseCommandLine(),
      options);
  ASSERT_TRUE(child.IsValid());
  stdout_file.Close();

  int exit_code = -1;
  ASSERT_TRUE(base::WaitForMultiprocessTestChildExit(
      child, TestTimeouts::action_max_timeout(), &exit_code));
  EXPECT_EQ(exit_code, 0);

  std::string output;
  ASSERT_TRUE(base::ReadFileToString(stdout_path, &output));
  EXPECT_NE(output.find("manual page could not be shown"), std::string::npos)
      << output;
}

}  // namespace
