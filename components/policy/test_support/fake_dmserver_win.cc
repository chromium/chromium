// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/policy/test_support/fake_dmserver.h"

#include <windows.h>

#include <string>
#include <string_view>

#include "base/command_line.h"
#include "base/containers/span.h"
#include "base/files/file.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/logging.h"
#include "base/process/launch.h"
#include "base/process/process.h"
#include "base/strings/string_util.h"
#include "base/win/scoped_handle.h"

namespace fakedms {
namespace {

// Launches `cmd` with `input` piped to stdin and stdout redirected to
// `output_file`. Returns an invalid process on failure.
base::Process LaunchProcessWithInput(const base::CommandLine& cmd,
                                     base::File& output_file,
                                     std::string_view input) {
  HANDLE raw_read = nullptr;
  HANDLE raw_write = nullptr;
  if (!::CreatePipe(&raw_read, &raw_write, nullptr, 0)) {
    LOG(ERROR) << "Failed to create pipe for protoc";
    return base::Process();
  }
  base::win::ScopedHandle read_handle(raw_read);
  base::win::ScopedHandle write_handle(raw_write);
  if (!::SetHandleInformation(read_handle.get(), HANDLE_FLAG_INHERIT,
                              HANDLE_FLAG_INHERIT) ||
      !::SetHandleInformation(output_file.GetPlatformFile(),
                              HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT)) {
    LOG(ERROR) << "Failed to configure handle inheritance for protoc";
    return base::Process();
  }

  base::LaunchOptions options;
  options.stdin_handle = read_handle.get();
  options.stdout_handle = output_file.GetPlatformFile();
  options.stderr_handle = INVALID_HANDLE_VALUE;
  options.handles_to_inherit = {read_handle.get(),
                                output_file.GetPlatformFile()};

  base::Process process = base::LaunchProcess(cmd, options);
  if (!process.IsValid()) {
    LOG(ERROR) << "Failed to launch protoc";
    return base::Process();
  }

  read_handle.Close();
  base::File pipe_writer(write_handle.Take());
  if (!input.empty() &&
      !pipe_writer.WriteAtCurrentPosAndCheck(base::as_byte_span(input))) {
    LOG(ERROR) << "Failed to write serialized proto to protoc stdin";
  }
  pipe_writer.Close();
  return process;
}

bool NormalizeLineEndings(const base::FilePath& path) {
  std::string output;
  if (!base::ReadFileToString(path, &output)) {
    return false;
  }
  base::ReplaceSubstringsAfterOffset(&output, 0, "\r\n", "\n");
  return base::WriteFile(path, output);
}

}  // namespace

base::FilePath FakeDMServer::ResolveAbsolutePath(const base::FilePath& path) {
  if (path.empty()) {
    return path;
  }
  base::FilePath abs_path = base::MakeAbsoluteFilePath(path);
  return abs_path.empty() ? path : abs_path;
}

namespace internal {

const base::FilePath::CharType kProtocBinaryName[] =
    FILE_PATH_LITERAL("protoc.exe");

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
  return NormalizeLineEndings(output_path);
}

}  // namespace internal

}  // namespace fakedms
