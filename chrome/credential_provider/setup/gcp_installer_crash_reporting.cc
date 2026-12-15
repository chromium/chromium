// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/credential_provider/setup/gcp_installer_crash_reporting.h"

#include <windows.h>

#include <string>
#include <utility>

#include "base/command_line.h"
#include "base/debug/leak_annotations.h"
#include "base/files/file_path.h"
#include "base/path_service.h"
#include "base/strings/utf_string_conversions.h"
#include "base/version.h"
#include "base/win/registry.h"
#include "build/branding_buildflags.h"
#include "chrome/credential_provider/common/gcp_strings.h"
#include "chrome/credential_provider/gaiacp/gcp_crash_reporter_client.h"
#include "chrome/credential_provider/gaiacp/gcp_crash_reporting_utils.h"
#include "chrome/credential_provider/setup/setup_utils.h"
#include "components/crash/core/app/crashpad.h"
#include "components/crash/core/common/crash_key.h"
#include "components/crash/core/common/crash_keys.h"

namespace credential_provider {

HRESULT ConfigureGcpInstallerCrashReporting(
    const base::CommandLine& command_line) {
  // This is inspired by work done in various parts of Chrome startup to connect
  // to the crash service. Since the installer does not split its work between
  // a stub .exe and a main .dll, crash reporting can be configured in one place
  // right here.

  base::FilePath crash_dir = GetFolderForCrashDumps();
  if (crash_dir.empty()) {
    // Crashpad cannot function without a directory in which to write.
    return HRESULT_FROM_WIN32(ERROR_CANNOT_MAKE);
  }

  GcpCrashReporterClient* crash_client =
      new GcpCrashReporterClient(std::move(crash_dir));
  ANNOTATE_LEAKING_OBJECT_PTR(crash_client);
  crash_reporter::SetCrashReporterClient(crash_client);

  crash_reporter::InitializeCrashpadWithEmbeddedHandler(true, "GCPW Installer",
                                                        "", base::FilePath());

  SetCommonCrashKeys(command_line);

#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  static crash_reporter::CrashKeyString<64> operation("operation");

  bool is_uninstall =
      command_line.HasSwitch(credential_provider::switches::kUninstall);

  operation.Set(is_uninstall ? "uninstall" : "install");
#endif  // BUILDFLAG(GOOGLE_CHROME_BRANDING)

  return S_OK;
}

}  // namespace credential_provider
