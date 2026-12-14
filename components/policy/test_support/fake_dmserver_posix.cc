// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/policy/test_support/fake_dmserver.h"

#include <unistd.h>

#include <string>
#include <string_view>

#include "base/check.h"
#include "base/command_line.h"
#include "base/files/file.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_file.h"
#include "base/logging.h"
#include "base/process/launch.h"
#include "base/process/process.h"
#include "base/strings/string_number_conversions.h"

namespace fakedms {
namespace {

// Launches `cmd` with `input` piped to stdin and stdout redirected to
// `output_file`. Returns an invalid process on failure.
base::Process LaunchProcessWithInput(const base::CommandLine& cmd,
                                     base::File& output_file,
                                     std::string_view input) {
  base::ScopedFD read_fd;
  base::ScopedFD write_fd;
  if (!base::CreatePipe(&read_fd, &write_fd)) {
    LOG(ERROR) << "Failed to create pipe for protoc";
    return base::Process();
  }

  base::LaunchOptions options;
  options.fds_to_remap.emplace_back(read_fd.get(), STDIN_FILENO);
  options.fds_to_remap.emplace_back(output_file.GetPlatformFile(),
                                    STDOUT_FILENO);

  base::Process process = base::LaunchProcess(cmd, options);
  if (!process.IsValid()) {
    LOG(ERROR) << "Failed to launch protoc";
    return base::Process();
  }

  read_fd.reset();
  if (!input.empty() && !base::WriteFileDescriptor(write_fd.get(), input)) {
    LOG(ERROR) << "Failed to write serialized proto to protoc stdin";
  }
  write_fd.reset();
  return process;
}

}  // namespace

base::FilePath FakeDMServer::ResolveAbsolutePath(const base::FilePath& path) {
  if (path.empty()) {
    return path;
  }
  return base::MakeAbsoluteFilePathNoResolveSymbolicLinks(path).value_or(path);
}

namespace internal {

const base::FilePath::CharType kProtocBinaryName[] =
    FILE_PATH_LITERAL("protoc");

base::File ParseStartupPipe(const base::CommandLine& command_line) {
  std::string pipe_str = command_line.GetSwitchValueASCII(kStartupPipeSwitch);
  int pipe_val;
  CHECK(base::StringToInt(pipe_str, &pipe_val))
      << "Expected an int value for --startup-pipe switch, but got: "
      << pipe_str;
  return base::File(base::ScopedFD(pipe_val));
}

bool RunCommandWithInputToFile(const base::CommandLine& cmd,
                               std::string_view input,
                               const base::FilePath& output_path) {
  base::File output_file(
      output_path, base::File::FLAG_CREATE_ALWAYS | base::File::FLAG_WRITE);
  if (!output_file.IsValid()) {
    LOG(ERROR) << "Failed to create textproto file: " << output_path;
    return false;
  }

  base::Process process = LaunchProcessWithInput(cmd, output_file, input);
  output_file.Close();
  if (!process.IsValid()) {
    return false;
  }

  int exit_code = -1;
  if (!process.WaitForExit(&exit_code) || exit_code != 0) {
    LOG(ERROR) << "protoc failed with exit code " << exit_code;
    return false;
  }
  return true;
}

}  // namespace internal

}  // namespace fakedms
