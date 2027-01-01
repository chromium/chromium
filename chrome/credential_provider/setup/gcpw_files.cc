// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/credential_provider/setup/gcpw_files.h"

#include <array>

#include "chrome/credential_provider/extension/extension_utils.h"

namespace credential_provider {

namespace {

constexpr base::FilePath::StringViewType kCredentialProviderDll =
    FILE_PATH_LITERAL("Gaia1_0.dll");

constexpr base::FilePath::StringViewType kEventLogProviderDll =
    FILE_PATH_LITERAL("gcp_eventlog_provider.dll");

// List of files to install.  If the file list is changed here, make sure to
// update the files added in make_setup.py.
constexpr std::array<base::FilePath::StringViewType, 4> kFileNames = {
    kCredentialProviderSetupExe,
    kEventLogProviderDll,
    kCredentialProviderExtensionExe,
    kCredentialProviderDll,  // Base name to the CP dll.
};

// List of dlls to register.  Must be a subset of kFileNames.
constexpr std::array<base::FilePath::StringViewType, 1> kRegisterDlls = {
    kCredentialProviderDll,
};

}  // namespace

GCPWFiles::~GCPWFiles() = default;

std::vector<base::FilePath::StringType> GCPWFiles::GetEffectiveInstallFiles() {
  std::vector<base::FilePath::StringType> files;
  for (base::FilePath::StringViewType file : kFileNames) {
    if (file == kCredentialProviderExtensionExe &&
        !extension::IsGCPWExtensionEnabled()) {
      continue;
    }
    files.emplace_back(file);
  }

  return files;
}

std::vector<base::FilePath::StringType> GCPWFiles::GetRegistrationFiles() {
  return std::vector<base::FilePath::StringType>(kRegisterDlls.begin(),
                                                 kRegisterDlls.end());
}

// static
GCPWFiles** GCPWFiles::GetInstanceStorage() {
  static GCPWFiles* instance = new GCPWFiles();
  return &instance;
}

// static
GCPWFiles* GCPWFiles::Get() {
  return *GetInstanceStorage();
}

}  // namespace credential_provider
