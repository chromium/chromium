// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <windows.h>

#include <delayimp.h>
#include <stdint.h>

#include <algorithm>
#include <array>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "base/base_paths.h"
#include "base/check.h"
#include "base/command_line.h"
#include "base/compiler_specific.h"
#include "base/containers/fixed_flat_set.h"
#include "base/files/file_path.h"
#include "base/files/memory_mapped_file.h"
#include "base/functional/bind.h"
#include "base/path_service.h"
#include "base/strings/cstring_view.h"
#include "base/strings/pattern.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/test/launcher/test_launcher.h"
#include "base/test/launcher/unit_test_launcher.h"
#include "base/test/test_suite.h"
#include "base/win/pe_image.h"
#include "build/branding_buildflags.h"
#include "build/build_config.h"
#include "chrome/common/buildflags.h"
#include "chrome/common/win/core_dlls.h"
#include "chrome/install_static/test/scoped_install_details.h"
#include "mojo/buildflags.h"
#include "testing/gmock/include/gmock/gmock-matchers.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest-spi.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace {

using DetailedImports = std::map<std::string, std::set<std::string>>;
using SupportedApiSets = std::map<std::string, size_t>;

// Generated static data - see `generate_allowed_imports.py` - module must be
// lowercase as we force imports to lowercase when we read the module. The
// ordinal of each function is also listed, as "#<ordinal>".
// e.g. const DetailedImports kAvailableImports = {
//     {"kernel32.dll", {"Function1", "#1", "Function2", "#2"}}};
const DetailedImports kAvailableImports = {
#include "chrome/test/delayload/supported_imports.inc"
};

// Highest min version of each ApiSet that is allowed - this file is checked in
// but can be regenerated using `generate_supported_apisets.py`.
// e.g. { "api-ms-win-core-synch-l1-2", 2}
// allows "api-ms-win-core-synch-l1-2-1.dll"
const SupportedApiSets kSupportedApiSets = {
#include "chrome/test/delayload/supported_apisets_10.0.17763.inc"
};

class DelayloadsTest : public testing::Test {
 protected:
  static bool ImportsCallback(const base::win::PEImage& image,
                              LPCSTR module,
                              PIMAGE_THUNK_DATA name_table,
                              PIMAGE_THUNK_DATA iat,
                              PVOID cookie) {
    std::vector<std::string>* import_list =
        reinterpret_cast<std::vector<std::string>*>(cookie);
    import_list->push_back(module);
    return true;
  }

  static bool DelayImportChunksCallback(const base::win::PEImage& image,
                                        PImgDelayDescr delay_descriptor,
                                        LPCSTR module,
                                        PIMAGE_THUNK_DATA name_table,
                                        PIMAGE_THUNK_DATA iat,
                                        PVOID cookie) {
    std::vector<std::string>* import_list =
        reinterpret_cast<std::vector<std::string>*>(cookie);
    import_list->push_back(module);
    return true;
  }

  static bool ModuleImportsCallback(const base::win::PEImage& image,
                                    LPCSTR module,
                                    DWORD ordinal,
                                    LPCSTR import_name,
                                    DWORD hint,
                                    PIMAGE_THUNK_DATA iat,
                                    PVOID cookie) {
    std::vector<std::string>* import_list =
        reinterpret_cast<std::vector<std::string>*>(cookie);
    import_list->push_back(import_name ? std::string(import_name)
                                       : "#" + base::NumberToString(ordinal));
    return true;
  }

  static std::vector<std::string> GetImports(
      const base::FilePath& module_path) {
    std::vector<std::string> imports;

    base::MemoryMappedFile module_mmap;
    CHECK(module_mmap.Initialize(module_path));

    base::win::PEImageAsData pe_image_data(
        reinterpret_cast<HMODULE>(module_mmap.mutable_bytes().data()));
    pe_image_data.EnumImportChunks(DelayloadsTest::ImportsCallback, &imports,
                                   nullptr);
    return imports;
  }

  static std::vector<std::string> GetImportsForModule(
      const base::FilePath& module_path,
      const char* target_module_name) {
    std::vector<std::string> imports;

    base::MemoryMappedFile module_mmap;
    CHECK(module_mmap.Initialize(module_path));

    base::win::PEImageAsData pe_image_data(
        reinterpret_cast<HMODULE>(module_mmap.mutable_bytes().data()));
    pe_image_data.EnumAllImports(DelayloadsTest::ModuleImportsCallback,
                                 &imports, target_module_name);
    return imports;
  }

  static std::vector<std::string> GetDelayImports(
      const base::FilePath& module_path) {
    std::vector<std::string> imports;

    base::MemoryMappedFile module_mmap;
    CHECK(module_mmap.Initialize(module_path));

    base::win::PEImageAsData pe_image_data(
        reinterpret_cast<HMODULE>(module_mmap.mutable_bytes().data()));
    pe_image_data.EnumDelayImportChunks(
        DelayloadsTest::DelayImportChunksCallback, &imports, nullptr);
    return imports;
  }
};

// Tests using this fixture validate that imports are available on the earliest
// supported Windows version.
class MinimumWindowsSupportTest : public DelayloadsTest {
 protected:
  // Internal modules that are expected to be imported by modules under test.
  void SetExtraAllowedImports(std::set<std::string> internal_modules) {
    modules_ = internal_modules;
  }

  void Validate(const std::wstring& module) {
    base::FilePath module_path;
    ASSERT_TRUE(base::PathService::Get(base::DIR_EXE, &module_path));
    ValidateImportsForEarliestWindowsVersion(module_path.Append(module),
                                             modules_);
  }

  // Validate ApiSet is supported.
  //  `import` - a normal import like 'chrome_elf.dll' or an ApiSet like
  //     'api-ms-win-core-synch-l1-2-0.dll'.
  // ApiSets are supported if the (name, major, minor) match, and the requested
  // subversion is <= the supported subversion.
  static bool SupportedApiSet(const std::string& import) {
    if (!base::StartsWith(import, "api-") || !base::EndsWith(import, ".dll")) {
      return false;
    }
    // Need at least api-{components}-l1-1-0.dll so > four dashes.
    if (std::ranges::count(import, '-') < 5) {
      return false;
    }

    // Want (requested_api: api-{components}-l1-1) and (requested_version: 0).
    const size_t last_dash = import.rfind("-");
    const size_t dot = import.rfind(".");
    size_t requested_version = 0;
    const auto requested_version_str =
        import.substr(last_dash + 1, dot - last_dash - 1);
    if (!base::StringToSizeT(requested_version_str, &requested_version)) {
      return false;
    }

    const auto requested_api = import.substr(0, last_dash);
    const auto api_to_max_ver = kSupportedApiSets.find(requested_api);
    if (api_to_max_ver == kSupportedApiSets.end()) {
      // ApiSet not supported.
      return false;
    }

    return requested_version <= api_to_max_ver->second;
  }

  static bool DetailedImportsCallback(const base::win::PEImage& image,
                                      const char* module,
                                      DWORD ordinal,
                                      const char* import_name,
                                      DWORD hint,
                                      IMAGE_THUNK_DATA* iat,
                                      void* cookie) {
    if (!module) {
      return false;
    }
    if (!import_name) {
      return true;
    }
    // Force module name to lowercase here.
    const std::string mod_str = base::ToLowerASCII(module);
    DetailedImports* imports = reinterpret_cast<DetailedImports*>(cookie);
    if (auto fn_names = imports->find(mod_str); fn_names != imports->end()) {
      fn_names->second.emplace(import_name);
    } else {
      std::set<std::string> empty_fn_names;
      empty_fn_names.emplace(import_name);
      imports->emplace(std::move(mod_str), std::move(empty_fn_names));
    }
    return true;
  }

  // Records every import in `cookie`, a DetailedImports. Module names keep
  // their case. An import by ordinal is recorded as "#<ordinal>".
  static bool DelayImportsCallback(const base::win::PEImage& image,
                                   const char* module,
                                   DWORD ordinal,
                                   const char* import_name,
                                   DWORD hint,
                                   IMAGE_THUNK_DATA* iat,
                                   void* cookie) {
    DetailedImports* imports = reinterpret_cast<DetailedImports*>(cookie);
    (*imports)[module].insert(import_name
                                  ? std::string(import_name)
                                  : "#" + base::NumberToString(ordinal));
    return true;
  }

  static DetailedImports GetDetailedImports(const base::FilePath& module_path) {
    base::MemoryMappedFile module_mmap;
    DetailedImports imports;

    CHECK(module_mmap.Initialize(module_path));
    base::win::PEImageAsData pe_image_data(
        reinterpret_cast<HMODULE>(module_mmap.mutable_bytes().data()));
    pe_image_data.EnumAllImports(
        MinimumWindowsSupportTest::DetailedImportsCallback, &imports, nullptr);
    return imports;
  }

  // Helper so that we can validate the checker in a little test.
  static void AreImportsOk(DetailedImports& imports,
                           const std::set<std::string>& extra_imports) {
    for (const auto& imports_entry : imports) {
      const std::string& module = imports_entry.first;
      auto available_functions = kAvailableImports.find(module);
      if (available_functions == kAvailableImports.end()) {
        // Unlisted modules must be provided by the Chrome build or be a
        // supported apiset.
        if (!SupportedApiSet(module)) {
          EXPECT_THAT(extra_imports, testing::Contains(module));
        }
      } else {
        // Imported functions must be available in earliest Windows version.
        for (const auto& function : imports_entry.second) {
          EXPECT_THAT(available_functions->second, testing::Contains(function));
        }
      }
    }
  }

  // Validate that any static (non-delayloaded) imported functions are available
  // in the earliest version of Windows that Chrome supports. If an unsupported
  // function is added to Chrome's imports Chrome and its crash reporting client
  // may fail to start.
  // `mod_path` - exe or dll (e.g. chrome.exe) to check.
  // `extra_imports` - modules from the build (e.g. chrome.exe can import
  // chrome_elf.dll or a supported apiset dll).
  static void ValidateImportsForEarliestWindowsVersion(
      const base::FilePath& mod_path,
      const std::set<std::string>& extra_imports) {
    DetailedImports imports = GetDetailedImports(mod_path);
    AreImportsOk(imports, extra_imports);
  }

  std::set<std::string> modules_;
};

// Run this test only in Release builds.
//
// These tests make sure that chrome.dll, and chrome.exe have only certain types
// of imports.
//
// In particular, we explicitly want to ensure user32.dll and its many related
// dlls are delayloaded and not automatically brought in via some other
// dependent dll. The primary reason for this is that the sandbox for the
// renderer process prevents user32 from working at all and therefore we have
// no reason to load the dll.
// However, they directly and indirectly depend on base, which has lots more
// imports than are allowed here.
//
// In release builds, the offending imports are all stripped since this
// depends on a relatively small portion of base.
//
// If you break these tests, you may have changed base or the Windows sandbox
// such that more system imports are required to link.
//
// Also note that the dlls are listed with specific case-sensitive names. If
// you fail a test double-check that casing of the name.
#if defined(NDEBUG) && !defined(COMPONENT_BUILD)

TEST_F(DelayloadsTest, ChromeDllDelayloadsCheck) {
  base::FilePath dll;
  ASSERT_TRUE(base::PathService::Get(base::DIR_EXE, &dll));
  dll = dll.Append(L"chrome.dll");
  std::vector<std::string> dll_imports = GetImports(dll);

  // Check that the dll has imports.
  ASSERT_LT(0u, dll_imports.size())
      << "Ensure the delayloads_unittests "
         "target was built, instead of delayloads_unittests.exe";

  static const char* const kValidFilePatterns[] = {
      "api-ms-win-mm-time-l1-1-0.dll",
      "chrome_elf.dll",
      "CRYPT32.dll",
      "DWrite.dll",
      "KERNEL32.dll",
      "ntdll.dll",
      "WS2_32.dll",
      // On 64 bit the Version API's like VerQueryValue come from VERSION.dll.
      // It depends on kernel32, advapi32 and api-ms-win-crt*.dll. This should
      // be ok.
      "VERSION.dll",
#if defined(ADDRESS_SANITIZER)
      "clang_rt.asan_dynamic-x86_64.dll",
#endif
  };

  // Make sure all of chrome.dll's imports are in the valid imports list.
  for (const std::string& dll_import : dll_imports) {
    bool match = false;
    for (const char* kValidFilePattern : kValidFilePatterns) {
      if (base::MatchPattern(dll_import, kValidFilePattern)) {
        match = true;
        break;
      }
    }
    EXPECT_TRUE(match) << "Illegal import in chrome.dll: " << dll_import;
  }
}

// Flaking on ASAN: https://crbug.com/40671543
#if defined(ADDRESS_SANITIZER)
#define MAYBE_ChromeDllLoadSanityTest DISABLED_ChromeDllLoadSanityTest
#else
#define MAYBE_ChromeDllLoadSanityTest ChromeDllLoadSanityTest
#endif
TEST_F(DelayloadsTest, MAYBE_ChromeDllLoadSanityTest) {
  // As a precaution to avoid affecting other tests, we need to ensure this is
  // executed in its own test process. This "test" will re-launch with custom
  // parameters to accomplish that.
  base::CommandLine new_test =
      base::CommandLine(base::CommandLine::ForCurrentProcess()->GetProgram());
  new_test.AppendSwitchASCII(
      base::kGTestFilterFlag,
      "DelayloadsTest.DISABLED_ChromeDllLoadSanityTestImpl");
  new_test.AppendSwitch("gtest_also_run_disabled_tests");
  new_test.AppendSwitch("single-process-tests");

  std::string output;
  ASSERT_TRUE(base::GetAppOutput(new_test, &output));
  std::string crash_string =
      "OK ] DelayloadsTest.DISABLED_ChromeDllLoadSanityTestImpl";

  if (output.find(crash_string) == std::string::npos) {
    GTEST_FAIL() << "Couldn't find\n"
                 << crash_string << "\n in output\n " << output;
  }
}

// Note: This test is not actually disabled, it's just tagged disabled so that
// the real run (above, in ChromeDllLoadSanityTest) can run it with an argument
// added to the command line.
TEST_F(DelayloadsTest, DISABLED_ChromeDllLoadSanityTestImpl) {
  base::FilePath dll;
  ASSERT_TRUE(base::PathService::Get(base::DIR_EXE, &dll));
  dll = dll.Append(L"chrome.dll");

  // We don't expect user32 to be loaded in delayloads_unittests. If this
  // test case fails, then it means that a dependency on user32 has crept into
  // the delayloads_unittests executable, which needs to be removed.
  // NOTE: it may be a secondary dependency of another system DLL.  If so,
  // try adding a "/DELAYLOAD:<blah>.dll" to the build.gn file.
  ASSERT_EQ(nullptr, ::GetModuleHandle(L"user32.dll"));
  ASSERT_EQ(nullptr, ::GetModuleHandle(L"winmm.dll"));

  HMODULE chrome_module_handle = ::LoadLibrary(dll.value().c_str());
  ASSERT_TRUE(chrome_module_handle != nullptr);

  // Loading chrome.dll should not load user32.dll or winmm.dll on Windows.
  EXPECT_EQ(nullptr, ::GetModuleHandle(L"user32.dll"));
  EXPECT_EQ(nullptr, ::GetModuleHandle(L"winmm.dll"));
}

#if BUILDFLAG(ENABLE_SEPARATE_RENDERER_BINARY)
MATCHER_P(MatchesAnyPattern, patterns, "") {
  return std::ranges::any_of(patterns, [&arg](std::string_view pattern) {
    return base::MatchPattern(arg, pattern);
  });
}

TEST_F(DelayloadsTest, ChromeRendererDllDelayloadsCheck) {
  base::FilePath dll;
  ASSERT_TRUE(base::PathService::Get(base::DIR_EXE, &dll));
  dll = dll.Append(L"chrome_renderer.dll");
  std::vector<std::string> dll_imports = GetImports(dll);

  // Check that the dll has imports.
  ASSERT_LT(0u, dll_imports.size())
      << "Ensure the delayloads_unittests "
         "target was built, instead of delayloads_unittests.exe";

  static constexpr auto kValidFilePatterns = std::to_array<std::string_view>({
      "api-ms-win-mm-time-l1-1-0.dll",
      "chrome_elf.dll",
      "CRYPT32.dll",
      "DWrite.dll",
      "KERNEL32.dll",
      "ntdll.dll",
      "WS2_32.dll",
      // On 64 bit the Version API's like VerQueryValue come from VERSION.dll.
      // It depends on kernel32, advapi32 and api-ms-win-crt*.dll. This should
      // be ok.
      "VERSION.dll",
#if defined(ADDRESS_SANITIZER)
      "clang_rt.asan_dynamic-x86_64.dll",
#endif
  });

  // Make sure all of chrome_renderer.dll's imports are in the valid imports
  // list.
  EXPECT_THAT(dll_imports,
              testing::Each(MatchesAnyPattern(kValidFilePatterns)));
}

// Flaking on ASAN: https://crbug.com/40671543
#if defined(ADDRESS_SANITIZER)
#define MAYBE_ChromeRendererDllLoadSanityTest \
  DISABLED_ChromeRendererDllLoadSanityTest
#else
#define MAYBE_ChromeRendererDllLoadSanityTest ChromeRendererDllLoadSanityTest
#endif
TEST_F(DelayloadsTest, MAYBE_ChromeRendererDllLoadSanityTest) {
  base::CommandLine new_test =
      base::CommandLine(base::CommandLine::ForCurrentProcess()->GetProgram());
  new_test.AppendSwitchASCII(
      base::kGTestFilterFlag,
      "DelayloadsTest.DISABLED_ChromeRendererDllLoadSanityTestImpl");
  new_test.AppendSwitch("gtest_also_run_disabled_tests");
  new_test.AppendSwitch("single-process-tests");

  std::string output;
  ASSERT_TRUE(base::GetAppOutput(new_test, &output));
  std::string crash_string =
      "OK ] DelayloadsTest.DISABLED_ChromeRendererDllLoadSanityTestImpl";

  if (output.find(crash_string) == std::string::npos) {
    GTEST_FAIL() << "Couldn't find\n"
                 << crash_string << "\n in output\n " << output;
  }
}

// Note: This test is not actually disabled, it's just tagged disabled so that
// the real run (above, in ChromeRendererDllLoadSanityTest) can run it with an
// argument added to the command line.
TEST_F(DelayloadsTest, DISABLED_ChromeRendererDllLoadSanityTestImpl) {
  base::FilePath dll;
  ASSERT_TRUE(base::PathService::Get(base::DIR_EXE, &dll));
  dll = dll.Append(L"chrome_renderer.dll");

  ASSERT_EQ(nullptr, ::GetModuleHandle(L"user32.dll"));
  ASSERT_EQ(nullptr, ::GetModuleHandle(L"winmm.dll"));

  HMODULE chrome_renderer_module_handle = ::LoadLibrary(dll.value().c_str());
  ASSERT_TRUE(chrome_renderer_module_handle != nullptr);

  // Loading chrome_renderer.dll should not load user32.dll or winmm.dll on
  // Windows.
  EXPECT_EQ(nullptr, ::GetModuleHandle(L"user32.dll"));
  EXPECT_EQ(nullptr, ::GetModuleHandle(L"winmm.dll"));
}
#endif  // BUILDFLAG(ENABLE_SEPARATE_RENDERER_BINARY)

TEST_F(DelayloadsTest, ChromeElfDllDelayloadsCheck) {
  base::FilePath dll;
  ASSERT_TRUE(base::PathService::Get(base::DIR_EXE, &dll));
  dll = dll.Append(L"chrome_elf.dll");
  std::vector<std::string> dll_imports = GetImports(dll);

  // Check that the dll has imports.
  ASSERT_LT(0u, dll_imports.size())
      << "Ensure the delayloads_unittests "
         "target was built, instead of delayloads_unittests.exe";

  // Allowlist of modules that do not delayload.
  static const char* const kValidFilePatterns[] = {
      "api-ms-win-mm-time-l1-1-0.dll",
      "KERNEL32.dll",
      "ntdll.dll",
      // On 64 bit the Version API's like VerQueryValue come from VERSION.dll.
      // It depends on kernel32, advapi32 and api-ms-win-crt*.dll. This should
      // be ok.
      "VERSION.dll",
#if defined(ADDRESS_SANITIZER)
      "clang_rt.asan_dynamic-x86_64.dll",
#endif
  };

  // Make sure all of ELF's imports are in the valid imports list.
  for (const std::string& dll_import : dll_imports) {
    bool match = false;
    for (const char* kValidFilePattern : kValidFilePatterns) {
      if (base::MatchPattern(dll_import, kValidFilePattern)) {
        match = true;
        break;
      }
    }
    ASSERT_TRUE(match) << "Illegal import in chrome_elf.dll: " << dll_import;
  }
}

TEST_F(DelayloadsTest, ChromeElfDllLoadSanityTest) {
  // chrome_elf will try to launch crashpad_handler by reinvoking the current
  // binary with --type=crashpad-handler if not already running that way. To
  // avoid that, we relaunch and run the real test body manually, adding that
  // command line argument, as we're only trying to confirm that user32.dll
  // doesn't get loaded by import table when chrome_elf.dll does.
  base::CommandLine new_test =
      base::CommandLine(base::CommandLine::ForCurrentProcess()->GetProgram());
  new_test.AppendSwitchASCII(
      base::kGTestFilterFlag,
      "DelayloadsTest.DISABLED_ChromeElfDllLoadSanityTestImpl");
  new_test.AppendSwitchASCII("type", "crashpad-handler");
  new_test.AppendSwitch("gtest_also_run_disabled_tests");
  new_test.AppendSwitch("single-process-tests");

  std::string output;
  ASSERT_TRUE(base::GetAppOutput(new_test, &output));
  std::string crash_string =
      "OK ] DelayloadsTest.DISABLED_ChromeElfDllLoadSanityTestImpl";

  if (output.find(crash_string) == std::string::npos) {
    GTEST_FAIL() << "Couldn't find\n"
                 << crash_string << "\n in output\n " << output;
  }
}

// Note: This test is not actually disabled, it's just tagged disabled so that
// the real run (above, in ChromeElfDllLoadSanityTest) can run it with an
// argument added to the command line.
TEST_F(DelayloadsTest, DISABLED_ChromeElfDllLoadSanityTestImpl) {
  base::FilePath dll;
  ASSERT_TRUE(base::PathService::Get(base::DIR_EXE, &dll));
  dll = dll.Append(L"chrome_elf.dll");

  // We don't expect user32 to be loaded in delayloads_unittests. If this
  // test case fails, then it means that a dependency on user32 has crept into
  // the delayloads_unittests executable, which needs to be removed.
  // NOTE: it may be a secondary dependency of another system DLL.  If so,
  // try adding a "/DELAYLOAD:<blah>.dll" to the build.gn file.
  ASSERT_EQ(nullptr, ::GetModuleHandle(L"user32.dll"));

  HMODULE chrome_elf_module_handle = ::LoadLibrary(dll.value().c_str());
  ASSERT_TRUE(chrome_elf_module_handle != nullptr);
  // Loading chrome_elf.dll should not load user32.dll
  EXPECT_EQ(nullptr, ::GetModuleHandle(L"user32.dll"));
  // Note: Do not unload the chrome_elf DLL in any test where the elf hook has
  // been applied (browser process type only).  This results in the shim code
  // disappearing, but ntdll hook remaining, followed in tests by fireworks.
  EXPECT_TRUE(::FreeLibrary(chrome_elf_module_handle));
}

TEST_F(DelayloadsTest, ChromeExeDelayloadsCheck) {
  base::FilePath exe;
  ASSERT_TRUE(base::PathService::Get(base::DIR_EXE, &exe));
  exe = exe.Append(L"chrome.exe");
  std::vector<std::string> exe_imports = GetImports(exe);

  // Check that chrome.exe has imports.
  ASSERT_LT(0u, exe_imports.size())
      << "Ensure the delayloads_unittests "
         "target was built, instead of delayloads_unittests.exe";

  // Allowlist of modules that do not delayload.
  static const char* const kValidFilePatterns[] = {
      "api-ms-win-mm-time-l1-1-0.dll",
      "KERNEL32.dll",
      "ntdll.dll",
      "chrome_elf.dll",
      // On 64 bit the Version API's like VerQueryValue come from VERSION.dll.
      // It depends on kernel32, advapi32 and api-ms-win-crt*.dll. This should
      // be ok.
      "VERSION.dll",
#if defined(ADDRESS_SANITIZER)
      "clang_rt.asan_dynamic-x86_64.dll",
      // The ASan runtime uses the synchapi (see crbug.com/40192760).
      "api-ms-win-core-synch-l1-2-0.dll",
#endif
  };

  // Make sure all of chrome.exe's imports are in the valid imports list.
  for (const std::string& exe_import : exe_imports) {
    bool match = false;
    for (const char* kValidFilePattern : kValidFilePatterns) {
      if (base::MatchPattern(exe_import, kValidFilePattern)) {
        match = true;
        break;
      }
    }
    EXPECT_TRUE(match) << "Illegal import in chrome.exe: " << exe_import;
  }
}

#if BUILDFLAG(ENABLE_SEPARATE_RENDERER_BINARY) && !defined(ADDRESS_SANITIZER)
// Advisory test verifying that chrome_renderer.dll does not gain any new
// loaded or delayloaded imports, or new ntdll.dll imported functions, beyond
// the current allowlisted sets.
//
// This test is advisory and its allowlists can be updated, but any changes
// require OWNERS review from a delayloads owner (chrome/test/delayload/OWNERS)
// while basic process compatibility is being developed.
//
// Module names are compared case-insensitively (lowercased); function names
// are compared case-sensitively.
TEST_F(DelayloadsTest, CheckChromeRendererImports) {
  base::FilePath dll;
  ASSERT_TRUE(base::PathService::Get(base::DIR_EXE, &dll));
  dll = dll.Append(L"chrome_renderer.dll");

  std::vector<std::string> dll_imports = GetImports(dll);
  ASSERT_LT(0u, dll_imports.size())
      << "Ensure the delayloads_unittests "
         "target was built, instead of delayloads_unittests.exe";

  static constexpr auto kAllowedImports =
      base::MakeFixedFlatSet<std::string_view>({
          "api-ms-win-mm-time-l1-1-0.dll",
          "chrome_elf.dll",
          "crypt32.dll",
          "dwrite.dll",
          "kernel32.dll",
          "ntdll.dll",
          "version.dll",
          "ws2_32.dll",
      });

  for (const std::string& dll_import : dll_imports) {
    EXPECT_TRUE(kAllowedImports.contains(base::ToLowerASCII(dll_import)))
        << "Unexpected import in chrome_renderer.dll: " << dll_import;
  }

  std::vector<std::string> ntdll_imports =
      GetImportsForModule(dll, "ntdll.dll");
  static constexpr auto kAllowedNtdllImports =
      base::MakeFixedFlatSet<std::string_view>({
          "NtQueryInformationProcess",
          "NtQueryObject",
          "NtQueryVolumeInformationFile",
          "NtWriteFile",
          "RtlGetLastNtStatus",
          "RtlNtStatusToDosError",
      });

  for (const std::string& ntdll_import : ntdll_imports) {
    EXPECT_TRUE(kAllowedNtdllImports.contains(ntdll_import))
        << "Unexpected ntdll.dll import in chrome_renderer.dll: "
        << ntdll_import;
  }

  std::vector<std::string> delay_imports = GetDelayImports(dll);
  static constexpr auto kAllowedDelayImports =
      base::MakeFixedFlatSet<std::string_view>({
          "advapi32.dll",
          "api-ms-win-core-handle-l1-1-0.dll",
          "api-ms-win-core-realtime-l1-1-1.dll",
          "api-ms-win-core-synch-l1-2-0.dll",
          "api-ms-win-core-winrt-l1-1-0.dll",
          "api-ms-win-core-winrt-string-l1-1-0.dll",
          "api-ms-win-power-base-l1-1-0.dll",
          "api-ms-win-shcore-scaling-l1-1-1.dll",
          "bcrypt.dll",
          "bcryptprimitives.dll",
          "bthprops.cpl",
          "cfgmgr32.dll",
          "comctl32.dll",
          "d3d11.dll",
          "d3d12.dll",
          "dbghelp.dll",
          "dcomp.dll",
          "dhcpcsvc.dll",
          "dwmapi.dll",
          "dxgi.dll",
          "gdi32.dll",
          "hid.dll",
          "iphlpapi.dll",
          "mf.dll",
          "mfplat.dll",
          "mfreadwrite.dll",
          "mmdevapi.dll",
          "ncrypt.dll",
          "ole32.dll",
          "oleacc.dll",
          "oleaut32.dll",
          "pdh.dll",
          "propsys.dll",
          "secur32.dll",
          "setupapi.dll",
          "shell32.dll",
          "shlwapi.dll",
          "tbs.dll",
          "uiautomationcore.dll",
          "urlmon.dll",
          "user32.dll",
          "userenv.dll",
          "uxtheme.dll",
          "winhttp.dll",
          "winmm.dll",
          "winusb.dll",
          "wtsapi32.dll",
      });

  for (const std::string& delay_import : delay_imports) {
    EXPECT_TRUE(kAllowedDelayImports.contains(base::ToLowerASCII(delay_import)))
        << "Unexpected delayload import in chrome_renderer.dll: "
        << delay_import;
  }
}
#endif  // BUILDFLAG(ENABLE_SEPARATE_RENDERER_BINARY) &&
        // !defined(ADDRESS_SANITIZER)

TEST_F(MinimumWindowsSupportTest, ChromeElf) {
#if defined(ADDRESS_SANITIZER)
  SetExtraAllowedImports({"clang_rt.asan_dynamic-x86_64.dll"});
#endif
  Validate(L"chrome_elf.dll");
}

TEST_F(MinimumWindowsSupportTest, ChromeWer) {
#if defined(ADDRESS_SANITIZER)
  SetExtraAllowedImports({"clang_rt.asan_dynamic-x86_64.dll"});
#endif
  Validate(L"chrome_wer.dll");
}

TEST_F(MinimumWindowsSupportTest, ChromeExe) {
  SetExtraAllowedImports({
      "chrome_elf.dll",
#if defined(ADDRESS_SANITIZER)
      "clang_rt.asan_dynamic-x86_64.dll",
#endif
  });
  Validate(L"chrome.exe");
}

TEST_F(MinimumWindowsSupportTest, ChromeDll) {
  SetExtraAllowedImports({
      "chrome_elf.dll",
#if defined(ADDRESS_SANITIZER)
      "clang_rt.asan_dynamic-x86_64.dll",
#endif
  });
  Validate(L"chrome.dll");
}

#if BUILDFLAG(ENABLE_SEPARATE_RENDERER_BINARY)
TEST_F(MinimumWindowsSupportTest, ChromeRendererDll) {
  SetExtraAllowedImports({
      "chrome_elf.dll",
#if defined(ADDRESS_SANITIZER)
      "clang_rt.asan_dynamic-x86_64.dll",
#endif
  });
  Validate(L"chrome_renderer.dll");
}
#endif  // BUILDFLAG(ENABLE_SEPARATE_RENDERER_BINARY)

// Verifies that the functions that chrome.dll delay-loads from core DLLs, which
// are all resolved at browser startup, exist on the earliest supported Windows
// version.
TEST_F(MinimumWindowsSupportTest, ChromeDllCoreDllsDelayImports) {
  base::FilePath dll;
  ASSERT_TRUE(base::PathService::Get(base::DIR_EXE, &dll));
  base::MemoryMappedFile dll_mmap;
  ASSERT_TRUE(dll_mmap.Initialize(dll.Append(L"chrome.dll")));
  base::win::PEImageAsData pe_image_data(
      reinterpret_cast<HMODULE>(dll_mmap.mutable_bytes().data()));
  ASSERT_TRUE(pe_image_data.VerifyMagic());
  DetailedImports delay_imports;
  ASSERT_TRUE(pe_image_data.EnumAllDelayImports(
      MinimumWindowsSupportTest::DelayImportsCallback, &delay_imports,
      nullptr));

  for (base::cstring_view core_dll : kCoreDlls) {
    // Exact case match: `base::win::LoadAllImportsForDll()` is case-sensitive.
    const auto imports = delay_imports.find(std::string(core_dll));
    ASSERT_TRUE(imports != delay_imports.end())
        << "chrome.dll does not delay-load " << core_dll
        << " (the name must match the case of the delay-import directory)";

    const std::string module = base::ToLowerASCII(core_dll);

    const auto available = kAvailableImports.find(module);
    ASSERT_TRUE(available != kAvailableImports.end())
        << "No Windows 10 17763 export data for " << core_dll;

    for (const std::string& function : imports->second) {
      EXPECT_TRUE(available->second.contains(function))
          << core_dll << " does not export " << function
          << " on Windows 10 17763. Resolve it with GetProcAddress() instead "
             "of importing it.";
    }
  }
}

TEST_F(MinimumWindowsSupportTest, ChromeExtraDlls) {
#if defined(ADDRESS_SANITIZER)
  SetExtraAllowedImports({"clang_rt.asan_dynamic-x86_64.dll"});
#endif
  std::vector<std::wstring> extra_dlls = {
      L"d3dcompiler_47.dll",
#if !defined(ARCH_CPU_ARM64)
      // These are not yet supported for Arm64.
      L"dxcompiler.dll",
#endif  // !defined(ARCH_CPU_ARM64
      L"vk_swiftshader.dll", L"vulkan-1.dll"};
  for (const auto& dll : extra_dlls) {
    Validate(dll);
  }
}

#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
TEST_F(MinimumWindowsSupportTest, ChromeOptimizationGuide) {
  Validate(L"optimization_guide_internal.dll");
}
#endif

#endif  // NDEBUG && !COMPONENT_BUILD

TEST_F(DelayloadsTest, ChromeExeLoadSanityCheck) {
  base::FilePath exe;
  ASSERT_TRUE(base::PathService::Get(base::DIR_EXE, &exe));
  exe = exe.Append(L"chrome.exe");
  std::vector<std::string> exe_imports = GetImports(exe);

  // Check that chrome.exe has imports.
  ASSERT_LT(0u, exe_imports.size())
      << "Ensure the delayloads_unittests "
         "target was built, instead of delayloads_unittests.exe";

  // Chrome.exe's first import must be ELF.
  EXPECT_EQ("chrome_elf.dll", exe_imports[0])
      << "Illegal import order in chrome.exe (ensure the "
         "delayloads_unittests "
         "target was built, instead of just delayloads_unittests.exe)";
}

TEST_F(MinimumWindowsSupportTest, ValidateImportChecker) {
  // These may need to be updated if the checked-in imports file is updated.
  DetailedImports expected_ok = {
      {"ntdll.dll", {"DbgPrint"}},
      {"kernel32.dll", {"IsEnclaveTypeSupported", "CreatePseudoConsole"}},
  };
  AreImportsOk(expected_ok, {});
  // Tests exist to catch a repeat of crbug.com/40072176.
  // GetDpiAwarenessContextForProcess was added in Windows 10 1903 (18362).
  DetailedImports expected_missing = {
      {"user32.dll", {"GetDpiAwarenessContextForProcess"}},
  };
  EXPECT_NONFATAL_FAILURE(AreImportsOk(expected_missing, {}), "");
}

TEST_F(MinimumWindowsSupportTest, ValidateApisetChecker) {
  // These may need to be updated if the checked-in apiset file is updated.
  ASSERT_TRUE(SupportedApiSet("api-ms-win-core-synch-l1-2-0.dll"));
  ASSERT_FALSE(SupportedApiSet("api-ms-win-core-synch-l1-2-2.dll"));
  ASSERT_FALSE(SupportedApiSet("api-ms-win-core-synch-l1-3-0.dll"));
  ASSERT_TRUE(SupportedApiSet("api-ms-win-core-com-l1-1-2.dll"));
  ASSERT_FALSE(SupportedApiSet("api-ms-win-core-com-l1-1-3.dll"));
}

}  // namespace

int main(int argc, char** argv) {
  // Ensure that the CommandLine instance honors the command line passed in
  // instead of the default behavior on Windows which is to use the shell32
  // CommandLineToArgvW API. The delayloads_unittests test suite should
  // not depend on user32 directly or indirectly (For the curious shell32
  // depends on user32)
  base::CommandLine::InitUsingArgvForTesting(argc, argv);

  install_static::ScopedInstallDetails scoped_install_details;

  base::TestSuite test_suite(argc, argv);
  return base::LaunchUnitTests(
      argc, argv,
      base::BindOnce(&base::TestSuite::Run, base::Unretained(&test_suite)));
}
