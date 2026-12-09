// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/updater/crash_reporter.h"

#include <stdint.h>

#include <map>
#include <optional>
#include <string>
#include <vector>

#include "base/check.h"
#include "base/command_line.h"
#include "base/containers/span.h"
#include "base/containers/to_vector.h"
#include "base/files/file_path.h"
#include "base/logging.h"
#include "base/no_destructor.h"
#include "base/path_service.h"
#include "base/strings/strcat.h"
#include "base/strings/utf_string_conversions.h"
#include "build/build_config.h"
#include "chrome/updater/constants.h"
#include "chrome/updater/external_constants.h"
#include "chrome/updater/updater_branding.h"
#include "chrome/updater/updater_scope.h"
#include "chrome/updater/util/util.h"
#include "components/update_client/utils.h"
#include "third_party/crashpad/crashpad/client/crashpad_client.h"
#include "third_party/crashpad/crashpad/client/crashpad_info.h"
#include "third_party/crashpad/crashpad/handler/handler_main.h"
#include "url/gurl.h"

namespace updater {
namespace {

crashpad::CrashpadClient& GetCrashpadClient() {
  static base::NoDestructor<crashpad::CrashpadClient> crashpad_client;
  return *crashpad_client;
}

// Returns the command line arguments to start the crash handler process with.
std::vector<std::string> MakeCrashHandlerArgs(UpdaterScope updater_scope) {
  base::CommandLine command_line(base::CommandLine::NO_PROGRAM);
  command_line.AppendSwitch(kCrashHandlerSwitch);
  if (IsSystemInstall(updater_scope)) {
    command_line.AppendSwitch(kSystemSwitch);
  }
  if (base::CommandLine::ForCurrentProcess()->HasSwitch(kMonitorSelfSwitch)) {
    command_line.AppendSwitch(kMonitorSelfSwitch);
    if (updater_scope == UpdaterScope::kSystem) {
      command_line.AppendSwitchUTF8(kMonitorSelfSwitchArgument,
                                    base::StrCat({"--", kSystemSwitch}));
    }
  }

  // The first element in the command line arguments is the program name,
  // which must be skipped.
#if BUILDFLAG(IS_WIN)
  return base::ToVector(base::span(command_line.argv()).subspan(1u),
                        [](const auto& arg) { return base::WideToUTF8(arg); });
#else
  return base::ToVector(base::span(command_line.argv()).subspan(1u));
#endif
}

}  // namespace

void StartCrashReporter(UpdaterScope updater_scope,
                        const std::string& version,
                        CrashHandlerStart start) {
  // Crashpad uses `asynchronous_start` only on Windows.
  CHECK(start == CrashHandlerStart::kWait || BUILDFLAG(IS_WIN));
  const bool asynchronous_start = start == CrashHandlerStart::kAsync;
  static bool started = false;
  CHECK(!started);
  started = true;

  base::FilePath handler_path;
  base::PathService::Get(base::FILE_EXE, &handler_path);

  const std::optional<base::FilePath> database_path =
      EnsureCrashDatabasePath(updater_scope);
  if (!database_path) {
    LOG(ERROR) << "Failed to get the database path.";
    return;
  }

  std::map<std::string, std::string> annotations;
  annotations["ver"] = version;
  annotations["prod"] = CRASH_PRODUCT_NAME;

  // Save dereferenced memory from all registers on the crashing thread.
  // Crashpad saves up to 512 bytes per CPU register, and in the worst case,
  // ARM64 has 32 registers.
  static constexpr uint32_t kIndirectMemoryLimit = 32 * 512;
  crashpad::CrashpadInfo::GetCrashpadInfo()
      ->set_gather_indirectly_referenced_memory(crashpad::TriState::kEnabled,
                                                kIndirectMemoryLimit);
  crashpad::CrashpadClient& client = GetCrashpadClient();
  std::vector<base::FilePath> attachments;
  if (std::optional<base::FilePath> log_file = GetLogFilePath(updater_scope);
      log_file) {
    attachments.push_back(*std::move(log_file));
  }
  if (std::optional<base::FilePath> history_log_path =
          GetHistoryLogFilePath(updater_scope);
      history_log_path) {
    attachments.push_back(*std::move(history_log_path));
  }

  if (!client.StartHandler(
          handler_path, *database_path,
          /*metrics_dir=*/base::FilePath(),
          CreateExternalConstants()->CrashUploadURL().possibly_invalid_spec(),
          annotations, MakeCrashHandlerArgs(updater_scope),
          /*restartable=*/true, asynchronous_start, attachments)) {
    VLOG(1) << "Failed to start handler.";
    return;
  }

  VLOG(1) << (asynchronous_start ? "Crash handler is starting."
                                 : "Crash handler launched and ready.");
}

int CrashReporterMain() {
  base::CommandLine command_line = *base::CommandLine::ForCurrentProcess();
  CHECK(command_line.HasSwitch(kCrashHandlerSwitch));

  // Because of https://bugs.chromium.org/p/crashpad/issues/detail?id=82,
  // Crashpad fails on the presence of flags it doesn't handle.
  command_line.RemoveSwitch(kCrashHandlerSwitch);
  command_line.RemoveSwitch(kSystemSwitch);
  command_line.RemoveSwitch(kEnableLoggingSwitch);
  command_line.RemoveSwitch(kLoggingModuleSwitch);

  const std::vector<base::CommandLine::StringType> argv = command_line.argv();

  // |storage| must be declared before |argv_as_utf8|, to ensure it outlives
  // |argv_as_utf8|, which will hold pointers into |storage|.
  std::vector<std::string> storage;
  std::vector<char*> argv_as_utf8;
  storage.reserve(argv.size());
  argv_as_utf8.reserve(argv.size() + 1);
  for (const auto& arg : argv) {
    storage.push_back(update_client::StringTypeToUTF8(arg));
    argv_as_utf8.push_back(storage.back().data());
  }
  argv_as_utf8.push_back(nullptr);

  return crashpad::HandlerMain(argv.size(), argv_as_utf8.data(),
                               /*user_stream_sources=*/nullptr);
}

}  // namespace updater
