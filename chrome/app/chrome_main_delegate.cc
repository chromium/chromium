// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/app/chrome_main_delegate.h"

#include <stddef.h>

#include <string>
#include <string_view>
#include <variant>

#include "base/base_paths.h"
#include "base/check.h"
#include "base/command_line.h"
#include "base/compiler_specific.h"
#include "base/cpu.h"
#include "base/dcheck_is_on.h"
#include "base/features.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/i18n/icubridge/default_icu_locale.h"
#include "base/i18n/language_tag.h"
#include "base/i18n/tag_converters.h"
#include "base/immediate_crash.h"
#include "base/lazy_instance.h"
#include "base/metrics/histogram_macros.h"
#include "base/notreached.h"
#include "base/path_service.h"
#include "base/process/memory.h"
#include "base/process/process.h"
#include "base/process/process_handle.h"
#include "base/profiler/thread_group_profiler.h"
#include "base/rand_util.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/sys_string_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/thread_pool/thread_pool_instance.h"
#include "base/threading/hang_watcher.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "build/build_config.h"
#include "chrome/common/buildflags.h"
#include "chrome/common/channel_info.h"
#include "chrome/common/chrome_constants.h"
#include "chrome/common/chrome_content_client.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/chrome_paths.h"
#include "chrome/common/chrome_paths_internal.h"
#include "chrome/common/chrome_result_codes.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/common/chrome_version.h"
#include "chrome/common/crash_keys.h"
#include "chrome/common/logging_chrome.h"
#include "chrome/common/profiler/chrome_thread_group_profiler_client.h"
#include "chrome/common/profiler/chrome_thread_profiler_client.h"
#include "chrome/common/profiler/core_unwinders.h"
#include "chrome/common/profiler/main_thread_stack_sampling_profiler.h"
#include "chrome/common/profiler/process_type.h"
#include "chrome/common/url_constants.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/renderer/chrome_content_renderer_client.h"
#include "components/component_updater/component_updater_paths.h"
#include "components/content_settings/core/common/content_settings_pattern.h"
#include "components/crash/core/app/crash_reporter_client.h"
#include "components/crash/core/common/crash_key.h"
#include "components/crash/core/common/crash_keys.h"
#include "components/memory_system/initializer.h"
#include "components/memory_system/parameters.h"
#include "components/metrics/persistent_histograms.h"
#include "components/sampling_profiler/thread_profiler.h"
#include "components/startup_metric_utils/common/startup_metric_utils.h"
#include "components/version_info/channel.h"
#include "content/public/app/initialize_mojo_core.h"
#include "content/public/common/content_client.h"
#include "content/public/common/content_constants.h"
#include "content/public/common/content_paths.h"
#include "content/public/common/content_switches.h"
#include "content/public/common/main_function_params.h"
#include "content/public/common/profiling.h"
#include "content/public/common/url_constants.h"
#include "extensions/buildflags/buildflags.h"
#include "net/http/http_cache.h"
#include "net/url_request/url_request.h"
#include "pdf/buildflags.h"
#include "printing/buildflags/buildflags.h"
#include "services/tracing/public/cpp/stack_sampling/tracing_sampler_profiler.h"
#include "third_party/blink/public/common/features.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/resource/resource_bundle.h"
#include "ui/base/resource/scoped_startup_resource_bundle.h"
#include "ui/base/ui_base_switches.h"
#include "ui/webui/buildflags.h"

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS) || \
    BUILDFLAG(IS_MAC)
#include "components/webapps/isolated_web_apps/scheme.h"
#endif

#if BUILDFLAG(IS_WIN)
#include <malloc.h>

#include <algorithm>

#include "base/base_switches.h"
#include "base/files/important_file_writer_cleaner.h"
#include "base/process/launch.h"
#include "base/process/process_handle.h"
#include "base/win/current_module.h"
#include "base/win/dark_mode_support.h"
#include "base/win/elevation_util.h"
#include "base/win/resource_exhaustion.h"
#include "base/win/win_util.h"
#include "chrome/app/startup_timestamps_win.h"
#include "chrome/child/v8_crashpad_support_win.h"
#include "sandbox/win/src/sandbox.h"
#include "sandbox/win/src/sandbox_factory.h"
#include "third_party/abseil-cpp/absl/functional/overload.h"
#include "ui/base/resource/resource_bundle_win.h"
#endif  // BUILDFLAG(IS_WIN)

#if BUILDFLAG(IS_MAC)
#include "base/apple/foundation_util.h"
#include "chrome/app/chrome_main_mac.h"
#include "chrome/browser/mac/code_sign_clone_manager.h"
#include "chrome/browser/mac/relauncher.h"
#include "components/crash/core/common/objc_zombie.h"
#include "ui/base/l10n/l10n_util_mac.h"
#endif  // BUILDFLAG(IS_MAC)

#if BUILDFLAG(IS_POSIX)
#include <locale.h>
#include <signal.h>

#include "chrome/app/chrome_crash_reporter_client.h"
#endif  // BUILDFLAG(IS_POSIX)

#if BUILDFLAG(IS_CHROMEOS)
#include "ash/constants/ash_paths.h"
#include "ash/constants/ash_switches.h"
#include "base/system/sys_info.h"
#include "chromeos/ash/components/memory/memory.h"
#include "chromeos/ash/components/memory/mglru.h"
#include "chromeos/ash/experiences/arc/arc_util.h"
#include "chromeos/dbus/constants/dbus_paths.h"
#include "content/public/common/content_features.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_ANDROID)
#include "base/android/java_exception_reporter.h"
#include "base/android/library_loader/library_loader_hooks.h"
#include "chrome/browser/android/initialize_feature_list_android.h"
#include "chrome/browser/android/metrics/uma_session_stats.h"
#include "chrome/browser/flags/android/chrome_feature_list.h"
#include "chrome/common/chrome_descriptors_android.h"
#include "components/crash/android/pure_java_exception_handler.h"
#include "components/metrics/android_unconditional_persistent_histograms_field_trial.h"
#include "net/android/network_change_notifier_factory_android.h"
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_POSIX) && !BUILDFLAG(IS_MAC) && !BUILDFLAG(IS_ANDROID)
#include "v8/include/v8-wasm-trap-handler-posix.h"
#include "v8/include/v8.h"
#endif

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
#include "base/environment.h"
#endif

#if BUILDFLAG(IS_LINUX)
#include <errno.h>
#include <stdio.h>
#include <unistd.h>

#include "base/linux_util.h"
#include "base/nix/scoped_xdg_activation_token_injector.h"
#include "base/posix/safe_strerror.h"
#endif

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_ANDROID) || \
    BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
#include "components/crash/core/app/crashpad.h"
#endif

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
#include "extensions/common/constants.h"
#endif

#if BUILDFLAG(ENABLE_PDF)
#include "chrome/child/pdf_child_init.h"
#endif

#if !defined(BUILDING_CHROME_RENDERER)
#include "chrome/browser/buildflags.h"  // nogncheck
#include "chrome/browser/chrome_content_browser_client.h"  // nogncheck
#include "chrome/browser/chrome_resource_bundle_helper.h"  // nogncheck
#include "chrome/browser/defaults.h"  // nogncheck
#include "chrome/browser/headless/headless_mode_util.h"  // nogncheck
#include "chrome/browser/lifetime/browser_shutdown.h"  // nogncheck
#include "chrome/browser/metrics/chrome_feature_list_creator.h"  // nogncheck
#include "chrome/browser/startup_data.h"  // nogncheck
#include "chrome/gpu/chrome_content_gpu_client.h"  // nogncheck
#include "chrome/utility/chrome_content_utility_client.h"  // nogncheck
#include "components/devtools/devtools_pipe/devtools_pipe.h"  // nogncheck

#if BUILDFLAG(IS_WIN)
#include "chrome/browser/chrome_browser_main_win.h"  // nogncheck
#include "chrome/browser/first_run/upgrade_util.h"   // nogncheck
#include "chrome/browser/win/browser_util.h"  // nogncheck
#include "chrome/browser/win/isolated_browser/isolated_browser_support.h"  // nogncheck
#include "chrome/chrome_elf/chrome_elf_main.h"
#endif  // BUILDFLAG(IS_WIN)

#if BUILDFLAG(IS_MAC)
#include "chrome/browser/chrome_browser_application_mac.h"  // nogncheck
#include "chrome/browser/shell_integration.h"  // nogncheck
#endif  // BUILDFLAG(IS_MAC)

#if BUILDFLAG(IS_POSIX)
#include "components/webui/about/credit_utils.h"  // nogncheck
#endif  // BUILDFLAG(IS_POSIX)

#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ash/boot_times_recorder/boot_times_recorder.h"  // nogncheck
#include "chrome/browser/ash/dbus/ash_dbus_helper.h"  // nogncheck
#include "chrome/browser/ash/locale/startup_settings_cache.h"  // nogncheck
#include "chrome/browser/ash/schedqos/dbus_schedqos_state_handler.h"  // nogncheck
#endif  // BUILDFLAG(IS_CHROMEOS)

#if !BUILDFLAG(IS_ANDROID)
// Diagnostics is only available on non-android platforms.
#include "chrome/browser/diagnostics/diagnostics_controller.h"  // nogncheck
#include "chrome/browser/diagnostics/diagnostics_writer.h"  // nogncheck
#endif  // !BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_LINUX)
#include "ui/linux/display_server_utils.h"  // nogncheck
#endif  // BUILDFLAG(IS_LINUX)

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_ANDROID) || \
    BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/policy/policy_path_parser.h"  // nogncheck
#endif

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
#include "chrome/browser/extensions/startup_helper.h"  // nogncheck
#include "chrome/common/scoped_chrome_extensions_client.h"
#endif

#if BUILDFLAG(ENABLE_PROCESS_SINGLETON)
#include "chrome/browser/chrome_process_singleton.h"  // nogncheck
#include "chrome/browser/process_singleton.h"  // nogncheck
#endif  // BUILDFLAG(ENABLE_PROCESS_SINGLETON)

#if BUILDFLAG(IS_OZONE)
#include "ui/ozone/public/ozone_platform.h"  // nogncheck
#endif  // BUILDFLAG(IS_OZONE)

#if BUILDFLAG(CHROME_FOR_TESTING)
#include "chrome/browser/chrome_for_testing/config.h"  // nogncheck
#endif  // BUILDFLAG(CHROME_FOR_TESTING)
#endif  // !defined(BUILDING_CHROME_RENDERER)


#if !defined(BUILDING_CHROME_RENDERER)
base::LazyInstance<ChromeContentGpuClient>::DestructorAtExit
    g_chrome_content_gpu_client = LAZY_INSTANCE_INITIALIZER;
#endif  // !defined(BUILDING_CHROME_RENDERER)
base::LazyInstance<ChromeContentRendererClient>::DestructorAtExit
    g_chrome_content_renderer_client = LAZY_INSTANCE_INITIALIZER;

// static
base::span<const char* const>
ChromeMainDelegate::GetNonWildcardDomainNonPortSchemes() {
  static const char* const kNonWildcardDomainNonPortSchemes[] = {
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
      extensions::kExtensionScheme,
#endif
      chrome::kChromeSearchScheme,
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS) || \
    BUILDFLAG(IS_MAC)
      webapps::kIsolatedAppScheme,
#endif
      content::kChromeDevToolsScheme,    content::kChromeUIScheme,
      content::kChromeUIUntrustedScheme,
  };
  return kNonWildcardDomainNonPortSchemes;
}

namespace {

#if BUILDFLAG(IS_WIN)
#if !defined(BUILDING_CHROME_RENDERER)
// Early versions of Chrome incorrectly registered a chromehtml: URL handler,
// which gives us nothing but trouble. Avoid launching chrome this way since
// some apps fail to properly escape arguments.
bool HasDeprecatedArguments(const std::wstring& command_line) {
  const wchar_t kChromeHtml[] = L"chromehtml:";
  std::wstring command_line_lower = base::ToLowerASCII(command_line);
  // We are only searching for ASCII characters so this is OK.
  return (command_line_lower.find(kChromeHtml) != std::wstring::npos);
}

// Check if the browser process is launching elevated, and attempt to
// automatically de-elevate before process isolation or browser startup.
std::optional<int> MaybeAutoDeElevate(const base::CommandLine& command_line) {
  const char* const kNoRestartSwitches[] = {
      // Do not interfere with automation scenarios, which might want to launch
      // Chrome elevated.
      switches::kEnableAutomation,
      // Never attempt to de-elevate a second time.
      switches::kDoNotDeElevateOnLaunch,
      // Do not de-elevate in an isolated child browser process. If de-elevation
      // failed in the stub process, the isolated child must not attempt to
      // de-elevate.
      switches::kIsolated,
      // Do not de-elevate in a test.
      switches::kTestType,
  };
  for (const char* no_restart_switch : kNoRestartSwitches) {
    if (command_line.HasSwitch(no_restart_switch)) {
      return std::nullopt;
    }
  }

  // Do not attempt to de-elevate when UAC is disabled because it will not work.
  if (!base::win::UserAccountIsUnnecessarilyElevated()) {
    return std::nullopt;
  }

  base::CommandLine new_command_line(command_line);
  // Give a fully qualified .exe name.
  base::FilePath full_exe_name;
  if (base::PathService::Get(base::FILE_EXE, &full_exe_name)) {
    new_command_line.SetProgram(full_exe_name);
  }
  new_command_line.AppendSwitch(switches::kDoNotDeElevateOnLaunch);

  auto process_or_error = base::win::RunDeElevated(new_command_line);

  // The currently running browser can terminate safely if the new de-elevated
  // one has launched to replace it. Note, the
  // CHROME_RESULT_CODE_NORMAL_EXIT_AUTO_DE_ELEVATED error code ends up being
  // re-written to RESULT_CODE_NORMAL_EXIT in ChromeMain.
  if (process_or_error.has_value()) {
    return CHROME_RESULT_CODE_NORMAL_EXIT_AUTO_DE_ELEVATED;
  }

  // If re-launch fails, then proceed with the normal launch of the current
  // browser.
  return std::nullopt;
}
#endif  // !defined(BUILDING_CHROME_RENDERER)

// If we try to access a path that is not currently available, we want the call
// to fail rather than show an error dialog.
void SuppressWindowsErrorDialogs() {
  UINT new_flags = SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX;

  // Preserve existing error mode.
  UINT existing_flags = SetErrorMode(new_flags);
  SetErrorMode(existing_flags | new_flags);
}

bool IsSandboxedProcess() {
  typedef bool (*IsSandboxedProcessFunc)();
  IsSandboxedProcessFunc is_sandboxed_process_func =
      reinterpret_cast<IsSandboxedProcessFunc>(
          GetProcAddress(GetModuleHandle(NULL), "IsSandboxedProcess"));
  return is_sandboxed_process_func && is_sandboxed_process_func();
}

#endif  // BUILDFLAG(IS_WIN)

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
void AdjustLinuxOOMScore(const std::string& process_type) {
  int score = -1;

  if (process_type == switches::kUtilityProcess ||
      process_type == switches::kGpuProcess) {
    score = content::kMiscOomScore;
  } else if (process_type == switches::kZygoteProcess || process_type.empty()) {
    // For zygotes and unlabeled process types, we want to still make
    // them killable by the OOM killer.
    score = content::kZygoteOomScore;
  } else if (process_type == switches::kRendererProcess) {
    LOG(WARNING) << "process type 'renderer' "
                 << "should be created through the zygote.";
    // When debugging, this process type can end up being run directly, but
    // this isn't the typical path for assigning the OOM score for it.  Still,
    // we want to assign a score that is somewhat representative for debugging.
    score = content::kLowestRendererOomScore;
  } else {
    NOTREACHED() << "Unknown process type";
  }
  // In the case of a 0 score, still try to adjust it. Most likely the score is
  // 0 already, but it may not be if this process inherited a higher score from
  // its parent process.
  if (score > -1) {
    base::AdjustOOMScore(base::GetCurrentProcId(), score);
  }
}
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)

// Returns true if this subprocess type needs the ResourceBundle initialized
// and resources loaded.
bool SubprocessNeedsResourceBundle(const std::string& process_type) {
  return
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
      // The zygote process opens the resources for the renderers.
      process_type == switches::kZygoteProcess ||
#endif
#if BUILDFLAG(IS_MAC)
      // Mac needs them too for scrollbar related images and for sandbox
      // profiles.
      process_type == switches::kGpuProcess ||
#endif
      process_type == switches::kRendererProcess ||
      process_type == switches::kUtilityProcess;
}

#if !defined(BUILDING_CHROME_RENDERER)
#if BUILDFLAG(IS_POSIX) || BUILDFLAG(IS_WIN)
// Check for --version and --product-version; return true if we encountered
// one of these switches and should exit now.
bool HandleVersionSwitches(const base::CommandLine& command_line) {
#if BUILDFLAG(IS_MAC)
  const bool print_product_version = false;
#else
  const bool print_product_version =
      command_line.HasSwitch(switches::kProductVersion);
#endif
  if (!print_product_version && !command_line.HasSwitch(switches::kVersion)) {
    return false;
  }

#if BUILDFLAG(IS_WIN)
  // chrome.exe is a GUI-subsystem binary, so its stdout is not connected to
  // the launching console unless the caller redirected it (e.g., to a pipe).
  base::RouteStdioToConsole(/*create_console_if_not_found=*/false);
#endif

  if (print_product_version) {
    printf("%s\n", CHROME_VERSION_STRING);
  } else {
    printf("%s %s %s\n", PRODUCT_FULLNAME_STRING, CHROME_VERSION_STRING,
           chrome::GetChannelName(chrome::WithExtendedStable(true)).c_str());
  }
  fflush(stdout);
  return true;
}
#endif  // BUILDFLAG(IS_POSIX) || BUILDFLAG(IS_WIN)

#if BUILDFLAG(IS_POSIX)
bool HandleCreditsSwitch(const base::CommandLine& command_line) {
  if (!command_line.HasSwitch(switches::kCredits)) {
    return false;
  }

  // Load resources: about_credits.html is in component_resources.pak that is
  // re-packed into resources.pak.
  base::FilePath resource_dir;
  bool result = base::PathService::Get(base::DIR_ASSETS, &resource_dir);
  DUMP_WILL_BE_CHECK(result);

  // Ensure there is an instance of ResourceBundle that is initialized for
  // localized string resource accesses.
  ui::ScopedStartupResourceBundle ensure_startup_resource_bundle;

  base::FilePath resources_pak =
      resource_dir.Append(FILE_PATH_LITERAL("resources.pak"));

#if BUILDFLAG(IS_MAC) && !defined(COMPONENT_BUILD)
  // In non-component builds, check if a fallback in Resources/ folder is
  // available.
  if (!base::PathExists(resources_pak)) {
    resources_pak =
        resource_dir.Append(FILE_PATH_LITERAL("Resources/resources.pak"));
  }
#endif

  ui::ResourceBundle::GetSharedInstance().AddDataPackFromPath(
      resources_pak, ui::kScaleFactorNone);

  auto credits = about_ui::GetCredits(/**include_scripts=*/false);
  // If resources failed to load, about_ui::GetCredits returns
  // a malformed HTML doc containing `</body>\n</html>`.
  // When the resources loaded successfully, we get a huge document
  // (~8 MiB) instead.
  // We use a threshold of 100 characters to see if the resources
  // were loaded successfully.
  size_t resource_loading_threshold = 100;
  if (credits.size() < resource_loading_threshold) {
    printf("%s\n", "Failed to load credits.");
  } else {
    printf("%s\n", credits.c_str());
  }

  return true;
}

#if BUILDFLAG(IS_LINUX)
// Show the man page if --help or -h is on the command line. Returns true if a
// help switch was handled, in which case the process should exit.
bool HandleHelpSwitches(const base::CommandLine& command_line) {
  if (!command_line.HasSwitch(switches::kHelp) &&
      !command_line.HasSwitch(switches::kHelpShort)) {
    return false;
  }

  // The installed wrapper script sets CHROME_WRAPPER to its own path, whose
  // basename (e.g. google-chrome) matches the installed manual page.
  base::FilePath binary = command_line.GetProgram();
  if (std::optional<std::string> wrapper =
          base::Environment::Create()->GetVar("CHROME_WRAPPER");
      wrapper && !wrapper->empty()) {
    binary = base::FilePath(*wrapper);
  }
  const std::string name = binary.BaseName().value();
  execlp("man", "man", name.c_str(), nullptr);
  const int exec_errno = errno;

  // execlp() only returns on failure, e.g. when man is not installed. Print a
  // short usage message instead of crashing.
  printf(
      "Usage: %s [OPTION]... [FILE|URL]...\n\n"
      "The manual page could not be shown because \"man\" failed to run:\n"
      "%s\n"
      "Install man and run \"man %s\" for the full list of options.\n",
      name.c_str(), base::safe_strerror(exec_errno).c_str(), name.c_str());
  fflush(stdout);
  return true;
}
#endif  // BUILDFLAG(IS_LINUX)

#if !BUILDFLAG(IS_MAC) && !BUILDFLAG(IS_ANDROID)
void SIGTERMProfilingShutdown(int signal) {
  content::Profiling::Stop();
  struct sigaction sigact;
  UNSAFE_TODO(memset(&sigact, 0, sizeof(sigact)));
  sigact.sa_handler = SIG_DFL;
  CHECK_EQ(sigaction(SIGTERM, &sigact, nullptr), 0);
  raise(signal);
}

void SetUpProfilingShutdownHandler() {
  struct sigaction sigact;
  sigact.sa_handler = SIGTERMProfilingShutdown;
  sigact.sa_flags = SA_RESETHAND;
  sigemptyset(&sigact.sa_mask);
  CHECK_EQ(sigaction(SIGTERM, &sigact, nullptr), 0);
}
#endif  // !BUILDFLAG(IS_MAC) && !BUILDFLAG(IS_ANDROID)

#endif  // BUILDFLAG(IS_POSIX)
#endif  // !defined(BUILDING_CHROME_RENDERER)

// Returns true if the browser will exit before feature list initialization
// happens in the browser process.
bool WillExitBeforeBrowserFeatureListInitialization() {
#if BUILDFLAG(ENABLE_EXTENSIONS)
  base::CommandLine* command_line = base::CommandLine::ForCurrentProcess();

  // Note: empty value for --process-type indicates its the browser process.
  CHECK_EQ("", command_line->GetSwitchValueASCII(switches::kProcessType))
      << "This should only be invoked in the browser process.";

  if (command_line->HasSwitch(switches::kPackExtension)) {
    // --pack-extension results in immediately packing the extension and
    // exiting, and happens before the feature list is initialized.
    return true;
  }
#endif

  return false;
}

#if BUILDFLAG(ENABLE_EXTENSIONS) && !defined(BUILDING_CHROME_RENDERER)
std::optional<int> HandlePackExtensionSwitches(
    const base::CommandLine& command_line) {
  // If the command line specifies --pack-extension, attempt the pack extension
  // startup action and exit.
  if (!command_line.HasSwitch(switches::kPackExtension)) {
    return std::nullopt;
  }

  // This happens before the default flow for FeatureList initialization, but
  // packing an extension can depend on different base::Features. Thus, we
  // should have always created a stub FeatureList by this point.
  // See https://crbug.com/40946904.
  CHECK(WillExitBeforeBrowserFeatureListInitialization());
  CHECK(base::FeatureList::GetInstance());

  // Ensure there is an instance of ResourceBundle that is initialized for
  // localized string resource accesses.
  ui::ScopedStartupResourceBundle ensure_startup_resource_bundle;

  // Packing an extension requires an ExtensionsClient to validate and parse
  // extension manifests. In production, --pack-extension runs as a standalone
  // command-line action that exits immediately afterwards, so this
  // ScopedChromeExtensionsClient is scoped to this function and will not
  // coexist with or be recreated before BrowserProcessImpl.
  extensions::ScopedChromeExtensionsClient scoped_extensions_client;
  extensions::StartupHelper extension_startup_helper;
  std::u16string error_message;
  if (!extension_startup_helper.PackExtension(command_line, &error_message)) {
    if (!error_message.empty()) {
      LOG(ERROR) << error_message;
    }
    return CHROME_RESULT_CODE_PACK_EXTENSION_ERROR;
  }

  return CHROME_RESULT_CODE_NORMAL_EXIT_PACK_EXTENSION_SUCCESS;
}
#endif  // BUILDFLAG(ENABLE_EXTENSIONS) && !defined(BUILDING_CHROME_RENDERER)

#if !defined(BUILDING_CHROME_RENDERER)
#if BUILDFLAG(ENABLE_PROCESS_SINGLETON)
std::optional<int> AcquireProcessSingleton(
    const base::FilePath& user_data_dir) {
  // Take the Chrome process singleton lock. The process can become the
  // Browser process if it succeed to take the lock. Otherwise, the
  // command-line is sent to the actual Browser process and the current
  // process can be exited.
  ChromeProcessSingleton::CreateInstance(user_data_dir);

#if BUILDFLAG(IS_LINUX)
  // Read the xdg-activation token and set it in the command line for the
  // duration of the notification in order to ensure this is propagated to an
  // already running browser process if it exists.
  // If this is the only browser process the global token will be available for
  // use after this as well.
  // The activation token received from the launching app is used later when
  // activating an existing browser window.
  base::nix::ScopedXdgActivationTokenInjector activation_token_injector(
      *base::CommandLine::ForCurrentProcess(), *base::Environment::Create());
#endif
  ProcessSingleton::NotifyResult notify_result =
      ChromeProcessSingleton::GetInstance()->NotifyOtherProcessOrCreate();
  UMA_HISTOGRAM_ENUMERATION("Chrome.ProcessSingleton.NotifyResult",
                            notify_result, ProcessSingleton::kNumNotifyResults);

  switch (notify_result) {
    case ProcessSingleton::PROCESS_NONE:
      break;

    case ProcessSingleton::PROCESS_NOTIFIED: {
      // Ensure there is an instance of ResourceBundle that is initialized for
      // localized string resource accesses.
      ui::ScopedStartupResourceBundle startup_resource_bundle;
      printf("%s\n", base::SysWideToNativeMB(
                         base::UTF16ToWide(l10n_util::GetStringUTF16(
                             IDS_USED_EXISTING_BROWSER)))
                         .c_str());
      return CHROME_RESULT_CODE_NORMAL_EXIT_PROCESS_NOTIFIED;
    }

    case ProcessSingleton::PROFILE_IN_USE:
      return CHROME_RESULT_CODE_PROFILE_IN_USE;

    case ProcessSingleton::LOCK_ERROR:
      LOG(ERROR) << "Failed to create a ProcessSingleton for your profile "
                    "directory. This means that running multiple instances "
                    "would start multiple browser processes rather than "
                    "opening a new window in the existing process. Aborting "
                    "now to avoid profile corruption.";
      return CHROME_RESULT_CODE_PROFILE_IN_USE;
  }

  return std::nullopt;
}
#endif  // BUILDFLAG(ENABLE_PROCESS_SINGLETON)
#endif  // !defined(BUILDING_CHROME_RENDERER)

struct MainFunction {
  const char* name;
  int (*function)(content::MainFunctionParams);
};

#if !defined(BUILDING_CHROME_RENDERER)
void RemoveDisableWebSecuritySwitch() {
  LOG(ERROR) << "Web security may only be disabled if '--user-data-dir' is "
                "also specified with a non-default value.";
  base::CommandLine::ForCurrentProcess()->RemoveSwitch(
      switches::kDisableWebSecurity);
}

// Initializes the user data dir. Must be called before InitializeLocalState().
void InitializeUserDataDir(base::CommandLine* command_line) {
#if BUILDFLAG(IS_WIN)
  // Reach out to chrome_elf for the truth on the user data directory.
  // Note that in tests, this links to chrome_elf_test_stubs.
  wchar_t user_data_dir_buf[MAX_PATH], invalid_user_data_dir_buf[MAX_PATH];
  bool policy_set = false;

  // In tests this may return false, implying the user data dir should be unset.
  if (GetUserDataDirectoryThunk(user_data_dir_buf, std::size(user_data_dir_buf),
                                invalid_user_data_dir_buf,
                                std::size(invalid_user_data_dir_buf),
                                &policy_set)) {
    base::FilePath user_data_dir(user_data_dir_buf);
    if (invalid_user_data_dir_buf[0] != 0) {
      chrome::SetInvalidSpecifiedUserDataDir(
          base::FilePath(invalid_user_data_dir_buf));
      command_line->AppendSwitchPath(switches::kUserDataDir, user_data_dir);
    } else if (policy_set) {
      chrome::SetUserDataDirSetByPolicy();
    }
    CHECK(base::PathService::OverrideAndCreateIfNeeded(
        chrome::DIR_USER_DATA, user_data_dir, false, true));
  }
#else  // BUILDFLAG(IS_WIN)
  base::FilePath user_data_dir =
      command_line->GetSwitchValuePath(switches::kUserDataDir);
  std::string process_type =
      command_line->GetSwitchValueASCII(switches::kProcessType);

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
  // On Linux, Chrome does not support running multiple copies under different
  // DISPLAYs, so the profile directory can be specified in the environment to
  // support the virtual desktop use-case.
  if (user_data_dir.empty()) {
    std::unique_ptr<base::Environment> environment(base::Environment::Create());
    std::optional<std::string> user_data_dir_string =
        environment->GetVar("CHROME_USER_DATA_DIR");
    if (user_data_dir_string.has_value() &&
        base::IsStringUTF8(user_data_dir_string.value())) {
      user_data_dir =
          base::FilePath::FromUTF8Unsafe(user_data_dir_string.value());
    }
  }
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
#if BUILDFLAG(IS_MAC)
  const bool policy_set =
      policy::path_parser::CheckUserDataDirPolicy(&user_data_dir);
#endif  // BUILDFLAG(IS_MAC)

  const bool specified_directory_was_invalid =
      !user_data_dir.empty() &&
      !base::PathService::OverrideAndCreateIfNeeded(chrome::DIR_USER_DATA,
                                                    user_data_dir, false, true);
  // Save inaccessible or invalid paths so the user may be prompted later.
  if (specified_directory_was_invalid) {
    chrome::SetInvalidSpecifiedUserDataDir(user_data_dir);
  }
#if BUILDFLAG(IS_MAC)
  if (policy_set && !specified_directory_was_invalid) {
    chrome::SetUserDataDirSetByPolicy();
  }
#endif  // BUILDFLAG(IS_MAC)

  // Warn and fail early if the process fails to get a user data directory.
  if (!base::PathService::Get(chrome::DIR_USER_DATA, &user_data_dir)) {
    // If an invalid command-line or policy override was specified, the user
    // will be given an error with that value. Otherwise, use the directory
    // returned by PathService (or the fallback default directory) in the error.
    if (!specified_directory_was_invalid) {
      // base::PathService::Get() returns false and yields an empty path if it
      // fails to create DIR_USER_DATA. Retrieve the default value manually to
      // display a more meaningful error to the user in that case.
      if (user_data_dir.empty()) {
        chrome::GetDefaultUserDataDirectory(&user_data_dir);
      }
      chrome::SetInvalidSpecifiedUserDataDir(user_data_dir);
    }

    // The browser process (which is identified by an empty |process_type|) will
    // handle the error later; other processes that need the dir crash here.
    CHECK(process_type.empty()) << "Unable to get the user data directory "
                                << "for process type: " << process_type;
  }

  // Append the fallback user data directory to the commandline. Otherwise,
  // child or service processes will attempt to use the invalid directory.
  if (specified_directory_was_invalid) {
    command_line->AppendSwitchPath(switches::kUserDataDir, user_data_dir);
  }

#if BUILDFLAG(IS_CHROMEOS)
  // Set the same value to ash::DIR_USER_DATA. The directory should be already
  // created above, so `create` should be set to false.
  CHECK(base::PathService::OverrideAndCreateIfNeeded(
      ash::DIR_USER_DATA, user_data_dir, /*absolute=*/false, /*create=*/false));
#endif  // BUILDFLAG(IS_CHROMEOS)

#endif  // BUILDFLAG(IS_WIN)
}
#endif  // !defined(BUILDING_CHROME_RENDERER)

#if !BUILDFLAG(IS_ANDROID)
void InitLogging(const std::string& process_type) {
  logging::OldFileDeletionState file_state = logging::APPEND_TO_OLD_LOG_FILE;
  if (process_type.empty()) {
    file_state = logging::DELETE_OLD_LOG_FILE;
  }
  const base::CommandLine& command_line =
      *base::CommandLine::ForCurrentProcess();
  logging::InitChromeLogging(command_line, file_state);

#if BUILDFLAG(IS_CHROMEOS)
  // Log the Chrome version for information. Do so at WARNING level as that's
  // the min level on ChromeOS.
  if (process_type.empty()) {
    LOG(WARNING) << "This is Chrome version " << chrome::kChromeVersion
                 << " (not a warning)";
  }
#endif  // BUILDFLAG(IS_CHROMEOS)
}
#endif  // !BUILDFLAG(IS_ANDROID)

void RecordMainStartupMetrics(const StartupTimestamps& timestamps) {
  const base::TimeTicks now = base::TimeTicks::Now();

#if BUILDFLAG(IS_WIN)
  startup_metric_utils::GetCommon().RecordPreReadTime(
      timestamps.preread_begin_ticks, timestamps.preread_end_ticks,
      timestamps.preread_group);
#endif

  // On Android the main entry point time is the time when the Java code starts.
  // This happens before the shared library containing this code is even loaded.
  // The Java startup code has recorded that time, but the C++ code can't fetch
  // it from the Java side until it has initialized the JNI. See
  // ChromeMainDelegateAndroid.
#if !BUILDFLAG(IS_ANDROID)
  // On all other platforms, `timestamps.exe_entry_point_ticks` contains the exe
  // entry point time (on some platforms this is ChromeMain, on some it is
  // before).
#if BUILDFLAG(IS_WIN)
  const base::TimeTicks application_start_ticks =
      std::visit(absl::Overload{
                     [](base::TimeTicks ticks) {
                       CHECK(!ticks.is_null());
                       return ticks;
                     },
                     [now](base::TimeDelta qpc_delta) {
                       CHECK(!qpc_delta.is_zero());
                       return ResolveEntryPointQpcDelta(qpc_delta, now);
                     },
                 },
                 timestamps.exe_entry_point_ticks);
#else
  CHECK(!timestamps.exe_entry_point_ticks.is_null());
  const base::TimeTicks application_start_ticks =
      timestamps.exe_entry_point_ticks;
#endif
  startup_metric_utils::GetCommon().RecordApplicationStartTime(
      application_start_ticks);
#endif

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
  // Record the startup process creation time on supported platforms. On Android
  // this is recorded in ChromeMainDelegateAndroid.
  startup_metric_utils::GetCommon().RecordStartupProcessCreationTime(
      base::Process::Current().CreationTime());
#endif

  startup_metric_utils::GetCommon().RecordChromeMainEntryTime(now);
}

#if BUILDFLAG(IS_WIN) && !defined(BUILDING_CHROME_RENDERER)
constexpr wchar_t kOnResourceExhaustedMessage[] =
    L"Your computer has run out of resources and cannot start "
    PRODUCT_SHORTNAME_STRING
    L". Sign out of Windows or restart your computer and try again.";

void OnResourceExhausted() {
  // RegisterClassEx will fail if the session's pool of ATOMs is exhausted. This
  // appears to happen most often when the browser is being driven by automation
  // tools, though the underlying reason for this remains a mystery
  // (https://crbug.com/40925772). There is nothing that Chrome can do to
  // meaningfully run until the user restarts their session by signing out of
  // Windows or restarting their computer.
  if (!base::CommandLine::ForCurrentProcess()->HasSwitch(
          switches::kNoErrorDialogs)) {
    static constexpr wchar_t kMessageBoxTitle[] = L"System resource exhausted";
    ::MessageBox(nullptr, kOnResourceExhaustedMessage, kMessageBoxTitle, MB_OK);
  }
  base::Process::TerminateCurrentProcessImmediately(
      CHROME_RESULT_CODE_SYSTEM_RESOURCE_EXHAUSTED);
}

// Alternate version of the above handler that is used when running in headless
// mode.
void OnResourceExhaustedForHeadless() {
  LOG(ERROR) << kOnResourceExhaustedMessage;
  base::Process::TerminateCurrentProcessImmediately(EXIT_FAILURE);
}
#endif  // BUILDFLAG(IS_WIN) && !defined(BUILDING_CHROME_RENDERER)

bool IsCanaryDev() {
  const auto channel = chrome::GetChannel();
  return channel == version_info::Channel::CANARY ||
         channel == version_info::Channel::DEV;
}

bool IsHangWatcherCrashReportingEnabled() {
  const auto channel = chrome::GetChannel();
  const bool canary_dev_beta = (channel == version_info::Channel::CANARY ||
                                channel == version_info::Channel::DEV ||
                                channel == version_info::Channel::BETA);
  return canary_dev_beta || base::ShouldRecordSubsampledMetric(0.01);
}

#if !defined(BUILDING_CHROME_RENDERER)
bool ShouldUseLocalMemoryForPersistentHistograms(
    const content::ContentMainDelegate::InvokedInBrowserProcess&
        invoked_in_browser) {
  return !EXPENSIVE_TEST_LOGIC_IS_ON() && invoked_in_browser.is_running_test;
}
#endif  // !defined(BUILDING_CHROME_RENDERER)

}  // namespace

#if BUILDFLAG(IS_ANDROID)
ChromeMainDelegate::ChromeMainDelegate()
    : ChromeMainDelegate(StartupTimestamps{}) {}
#else
ChromeMainDelegate::ChromeMainDelegate() = default;
#endif

#if BUILDFLAG(IS_WIN) && !defined(BUILDING_CHROME_RENDERER)
ChromeMainDelegate::ChromeMainDelegate(const StartupTimestamps& timestamps,
                                       bool launched_from_main_dll_loader)
    : exe_entry_point_qpc_delta_(
          std::holds_alternative<base::TimeDelta>(
              timestamps.exe_entry_point_ticks)
              ? std::get<base::TimeDelta>(timestamps.exe_entry_point_ticks)
              : base::TimeDelta()),
      launched_from_main_dll_loader_(launched_from_main_dll_loader) {
#else
ChromeMainDelegate::ChromeMainDelegate(const StartupTimestamps& timestamps) {
#endif
  // Record startup metrics in the browser process. For component builds, there
  // is no way to know the type of process (process command line is not yet
  // initialized), so the function below will also be called in renderers.
  // This doesn't matter as it simply sets global variables.
  RecordMainStartupMetrics(timestamps);
}

#if !BUILDFLAG(IS_ANDROID)
ChromeMainDelegate::~ChromeMainDelegate() {
#if !defined(BUILDING_CHROME_RENDERER)
  std::string process_type =
      base::CommandLine::ForCurrentProcess()->GetSwitchValueASCII(
          switches::kProcessType);
  const bool is_browser_process = process_type.empty();
  if (is_browser_process) {
    browser_shutdown::RecordShutdownMetrics();
  }
#endif  // !defined(BUILDING_CHROME_RENDERER)
}
#else   // !BUILDFLAG(IS_ANDROID)
ChromeMainDelegate::~ChromeMainDelegate() = default;
#endif  // !BUILDFLAG(IS_ANDROID)

std::optional<int> ChromeMainDelegate::PostEarlyInitialization(
    InvokedIn invoked_in) {
  DUMP_WILL_BE_CHECK(base::ThreadPoolInstance::Get());
  const auto* invoked_in_browser =
      std::get_if<InvokedInBrowserProcess>(&invoked_in);
  if (!invoked_in_browser) {
    CommonEarlyInitialization();
    return std::nullopt;
  }

#if !defined(BUILDING_CHROME_RENDERER)
#if BUILDFLAG(ENABLE_PROCESS_SINGLETON)
  // The User Data dir is guaranteed to be valid as per InitializeUserDataDir.
  base::FilePath user_data_dir =
      base::PathService::CheckedGet(chrome::DIR_USER_DATA);

  // On platforms that support the process rendezvous, acquire the process
  // singleton. In case of failure, it means there is already a running browser
  // instance that handled the command-line.
  if (auto process_singleton_result = AcquireProcessSingleton(user_data_dir);
      process_singleton_result.has_value()) {
    // To ensure that the histograms emitted in this process are reported in
    // case of early exit, report the metrics accumulated this session with a
    // future session's metrics.
    DeferBrowserMetrics(user_data_dir);

#if BUILDFLAG(IS_WIN)
    // In the case the process is not the singleton process, the uninstall tasks
    // need to be executed here. A window will be displayed asking to close all
    // running instances.
    if (base::CommandLine::ForCurrentProcess()->HasSwitch(
            switches::kUninstall)) {
      // Ensure there is an instance of ResourceBundle that is initialized
      // for localized string resource accesses.
      ui::ScopedStartupResourceBundle startup_resource_bundle;
      return DoUninstallTasks(browser_util::IsBrowserAlreadyRunning());
    }
#endif

    return process_singleton_result;
  }
#endif

#if BUILDFLAG(IS_WIN)
  // Initialize the cleaner of left-behind tmp files now that the main thread
  // has its SequencedTaskRunner; see https://crbug.com/40687964.
  base::ImportantFileWriterCleaner::GetInstance().Initialize();

  // Make sure the 'uxtheme.dll' is pinned.
  base::win::AllowDarkModeForApp(true);
#endif

  // Schedule the cleanup of persistent histogram files. These tasks must only
  // be scheduled in the main browser after taking the process singleton. They
  // cannot be scheduled immediately after InstantiatePersistentHistograms()
  // because ThreadPool is not ready at that time yet. Skip when using
  // local-memory histogram storage in fast test builds to avoid creating unused
  // spare .pma files.
  if (!ShouldUseLocalMemoryForPersistentHistograms(*invoked_in_browser)) {
    base::FilePath metrics_dir;
    if (base::PathService::Get(chrome::DIR_USER_DATA, &metrics_dir)) {
      PersistentHistogramsCleanup(metrics_dir);
    }
  }

  // Chrome disallows cookies by default. All code paths that want to use
  // cookies need to go through one of Chrome's URLRequestContexts which have
  // a ChromeNetworkDelegate attached that selectively allows cookies again.
  net::URLRequest::SetDefaultCookiePolicyToBlock();

  // On Chrome OS, IPC (D-Bus, Crosapi) is required to create the FeatureList,
  // which depends on policy from an OS service. So, initialize it at this
  // timing.
#if BUILDFLAG(IS_CHROMEOS)
  // The feature list depends on BrowserPolicyConnectorAsh which depends
  // on DBus, so initialize it here. Some D-Bus clients may depend on feature
  // list, so initialize them separately later at the end of this function.
  ash::InitializeDBus();
#endif

  ChromeFeatureListCreator* chrome_feature_list_creator =
      chrome_content_browser_client_->startup_data()
          ->chrome_feature_list_creator();

  if (DidPerformEarlyInitialization()) {
#if BUILDFLAG(IS_ANDROID)
    // Java might have created Local State early, but deferred creating the
    // FeatureList (e.g. while fetching the first-run variations seed).
    variations::android::EnsureFeatureListInitialized();
#endif
  } else {
    // The DBus initialization above is needed for FeatureList creation here;
    // and features are needed for Mojo initialization.
    chrome_feature_list_creator->CreateFeatureList();
  }

#if BUILDFLAG(IS_WIN)
  // This runs before content::StartBrowserThreadPool().
  MaybeLoadAllImportsForCoreDlls(
      features::EagerlyResolveCoreDllsImportsTiming::kBeforeThreadPoolStart);
#endif

  content::InitializeMojoCore();

#if BUILDFLAG(IS_CHROMEOS)
  if (base::FeatureList::IsEnabled(features::kSchedQoSOnResourcedForChrome)) {
    ash::DBusSchedQOSStateHandler::Create(
        base::SequencedTaskRunner::GetCurrentDefault());
    base::Process::Current().InitializePriority();
  }
#endif  // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_WIN)
  ChromeProcessSingleton::GetInstance()
      ->ChromeProcessSingleton::InitializeFeatures();
#endif

  CommonEarlyInitialization();

  // Initializes the resource bundle and determines the locale.
  std::string actual_locale = LoadLocalState(
      chrome_feature_list_creator, invoked_in_browser->is_running_test);
  chrome_feature_list_creator->SetApplicationLocale(actual_locale);

#if BUILDFLAG(CHROME_FOR_TESTING)
  // Exit early if Chrome for Testing configuration is specified but cannot be
  // loaded. The error info will be sent to stderr.
  if (!chrome_for_testing::LoadConfig(
          chrome_feature_list_creator->local_state())) {
    return CHROME_RESULT_CODE_UNSUPPORTED_PARAM;
  }
#endif

  // On Chrome OS, initialize D-Bus clients that depend on feature list.
#if BUILDFLAG(IS_CHROMEOS)
  ash::InitializeFeatureListDependentDBus();
#endif

#if BUILDFLAG(IS_ANDROID)
  chrome_content_browser_client_->startup_data()->InitProfileKey();
  net::NetworkChangeNotifier::SetFactory(
      new net::NetworkChangeNotifierFactoryAndroid());
#endif

  bool record = true;
#if BUILDFLAG(IS_ANDROID)
  record =
      base::FeatureList::IsEnabled(chrome::android::kUmaBackgroundSessions);
#endif
  if (record) {
    chrome_content_browser_client_->startup_data()->RecordCoreSystemProfile();
  }

#if BUILDFLAG(IS_ANDROID)
  UmaSessionStats::OnStartup();
#endif

#if BUILDFLAG(IS_MAC)
  chrome::CacheChannelInfo();
#endif

  // TODO(crbug.com/40237627): Consider deferring this to run after
  // startup.
  RequestUnwindPrerequisitesInstallation(chrome::GetChannel());
#endif  // !defined(BUILDING_CHROME_RENDERER)

  return std::nullopt;
}

bool ChromeMainDelegate::ShouldCreateFeatureList(InvokedIn invoked_in) {
  // The //content layer is always responsible for creating the FeatureList in
  // child processes.
  if (std::holds_alternative<InvokedInChildProcess>(invoked_in)) {
    return true;
  }

  // Otherwise, normally the browser process in Chrome is responsible for
  // creating the FeatureList. The exception to this is if the browser will
  // perform some operation and then early-exit. In this case, we allow the
  // //content layer to create the FeatureList.
  return WillExitBeforeBrowserFeatureListInitialization();
}

bool ChromeMainDelegate::ShouldInitializeMojo(InvokedIn invoked_in) {
  return ShouldCreateFeatureList(invoked_in);
}

::variations::VariationsIdsProvider*
ChromeMainDelegate::CreateVariationsIdsProvider() {
#if defined(BUILDING_CHROME_RENDERER)
  NOTREACHED();
#else   // defined(BUILDING_CHROME_RENDERER)
  // At the time this method is called, the global browser instance is not yet
  // created. This means the `NetworkTimeTracker` is still owned by the
  // 'ChromeFeatureListCreator', which is within the `startup_data` held by the
  // `ChromeContentBrowserClient`. Once the global browser instance is
  // created, it will take over ownership of the NetworkTimeTracker.

  return chrome_content_browser_client_->startup_data()
      ->chrome_feature_list_creator()
      ->CreateVariationsIdsProvider();
#endif  // defined(BUILDING_CHROME_RENDERER)
}

void ChromeMainDelegate::CreateThreadPool(std::string_view name) {
  if (!DidPerformEarlyInitialization()) {
    // The ThreadGroupProfiler client must be set before thread pool is created.
    base::ThreadGroupProfiler::SetClient(
        std::make_unique<ChromeThreadGroupProfilerClient>());
    base::ThreadPoolInstance::Create(
        name, base::ThreadPoolInstance::RecordLockContention::kEnabled);
  }

  // The ThreadProfiler client must be set before main thread profiling is
  // started (below).
  sampling_profiler::ThreadProfiler::SetClient(
      std::make_unique<ChromeThreadProfilerClient>());

// `ChromeMainDelegateAndroid::PreSandboxStartup` creates the profiler a little
// later.
#if !BUILDFLAG(IS_ANDROID)
  // Start the sampling profiler as early as possible - namely, once the thread
  // pool has been created.
  sampling_profiler_ = std::make_unique<MainThreadStackSamplingProfiler>();
#endif
}

void ChromeMainDelegate::CommonEarlyInitialization() {
  const base::CommandLine* const command_line =
      base::CommandLine::ForCurrentProcess();
  std::string process_type =
      command_line->GetSwitchValueASCII(switches::kProcessType);
  bool is_browser_process = process_type.empty();

  // Enable Split cache by default here and not in content/ so as to not
  // impact non-Chrome embedders like WebView, Cronet etc. This only enables
  // it if not already overridden by command line, field trial etc.
  net::HttpCache::SplitCacheFeatureEnableByDefault();

  // Similarly, enable network state partitioning by default.
  net::NetworkAnonymizationKey::PartitionByDefault();

  // Start memory observation as early as possible so it can start recording
  // memory allocations. This includes heap profiling.
  InitializeMemorySystem();

  if (is_browser_process) {
#if BUILDFLAG(IS_CHROMEOS)
    ash::InitializeMGLRU();
    ash::LockMainProgramText();
#endif
  }

  // Initialize the HangWatcher.
  base::HangWatcher::ProcessType hang_watcher_process_type;
  if (process_type.empty()) {
    hang_watcher_process_type = base::HangWatcher::ProcessType::kBrowserProcess;
  } else if (process_type == switches::kGpuProcess) {
    hang_watcher_process_type = base::HangWatcher::ProcessType::kGPUProcess;
  } else if (process_type == switches::kRendererProcess) {
    hang_watcher_process_type =
        base::HangWatcher::ProcessType::kRendererProcess;
  } else if (process_type == switches::kUtilityProcess) {
    hang_watcher_process_type = base::HangWatcher::ProcessType::kUtilityProcess;
  } else {
    hang_watcher_process_type = base::HangWatcher::ProcessType::kUnknownProcess;
  }

  base::HangWatcher::InitializeOnMainThread(
      hang_watcher_process_type, IsHangWatcherCrashReportingEnabled());

  base::features::Init();
}

#if BUILDFLAG(IS_WIN)
bool ChromeMainDelegate::ShouldHandleConsoleControlEvents() {
  // Handle console control events so that orderly shutdown can be performed by
  // ChromeContentBrowserClient's override of SessionEnding.
  return true;
}
#endif

void ChromeMainDelegate::SetupTracing() {
  // It is necessary to reset the unique_ptr before assigning a new value to it.
  // This is to ensure that g_main_thread_instance inside
  // tracing_sampler_profiler.cc comes out correctly -- the old
  // TracingSamplerProfiler must destruct and clear g_main_thread_instance
  // before CreateOnMainThread() runs.
  tracing_sampler_profiler_.reset();

#if BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_LINUX)
  // Don't set up tracing in zygotes. Zygotes don't do much, and the tracing
  // system won't work after a fork because all the thread IDs will change.
  if (base::CommandLine::ForCurrentProcess()->GetSwitchValueASCII(
          switches::kProcessType) == switches::kZygoteProcess) {
    return;
  }
#endif  // #if BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_LINUX)

  // We pass in CreateCoreUnwindersFactory here since it lives in the chrome/
  // layer while TracingSamplerProfiler is outside of chrome/.
  //
  // When we're the browser on android, use only libunwindstack for the tracing
  // sampler profiler because it can support java frames which is essential for
  // the main thread.
  base::RepeatingCallback tracing_factory =
      base::BindRepeating(&CreateCoreUnwindersFactory);
  tracing::TracingSamplerProfiler::UnwinderType unwinder_type =
      tracing::TracingSamplerProfiler::UnwinderType::kCustomAndroid;
#if BUILDFLAG(IS_ANDROID)
  // If we are the browser process (missing process type), then use the
  // experimental libunwindstack unwinder.
  if (!base::CommandLine::ForCurrentProcess()->HasSwitch(
          switches::kProcessType)) {
    tracing_factory = base::BindRepeating(&CreateLibunwindstackUnwinderFactory);
    unwinder_type = tracing::TracingSamplerProfiler::UnwinderType::
        kLibunwindstackUnwinderAndroid;
  }
#endif
  tracing_sampler_profiler_ =
      tracing::TracingSamplerProfiler::CreateOnMainThread(
          std::move(tracing_factory), unwinder_type);
}

std::optional<int> ChromeMainDelegate::BasicStartupComplete() {
  crash_reporter::InitializeCrashKeys();

#if BUILDFLAG(IS_CHROMEOS)
  ash::BootTimesRecorder::Get()->SaveChromeMainStats();
#endif

#if !defined(BUILDING_CHROME_RENDERER)
  const base::CommandLine& command_line =
      *base::CommandLine::ForCurrentProcess();
#endif  // !defined(BUILDING_CHROME_RENDERER)

  // Only allow disabling web security via the command-line flag if the user has
  // specified a distinct profile directory. This still enables tests to disable
  // web security by setting the kWebKitWebSecurityEnabled pref directly.
  //
  // PreSandboxStartup() checks the effective directory once it exists.
#if !defined(BUILDING_CHROME_RENDERER)
  if (command_line.HasSwitch(switches::kDisableWebSecurity)) {
    base::FilePath default_user_data_dir;
    chrome::GetDefaultUserDataDirectory(&default_user_data_dir);
    const base::FilePath specified_user_data_dir =
        command_line.GetSwitchValuePath(switches::kUserDataDir)
            .StripTrailingSeparators();
    if (specified_user_data_dir.empty() ||
        specified_user_data_dir == default_user_data_dir) {
      RemoveDisableWebSecuritySwitch();
    }
  }
#endif  // !defined(BUILDING_CHROME_RENDERER)

#if !defined(BUILDING_CHROME_RENDERER)
  const bool is_browser = !command_line.HasSwitch(switches::kProcessType);
#if BUILDFLAG(IS_WIN)
  if (is_browser) {
    CHECK(!command_line.HasSwitch(switches::kChildModuleVersion));
    CHECK(!command_line.HasSwitch(switches::kChildModuleUserPathComponent));
  }
#endif

  // The DevTools remote debugging pipe file descriptors need to be checked
  // before any other files are opened, see https://crbug.com/40259890.
#if BUILDFLAG(IS_WIN)
  const bool pipes_are_specified_explicitly =
      command_line.HasSwitch(::switches::kRemoteDebuggingIoPipes);
#else
  const bool pipes_are_specified_explicitly = false;
#endif

  if (is_browser && command_line.HasSwitch(::switches::kRemoteDebuggingPipe) &&
      !pipes_are_specified_explicitly &&
      !devtools_pipe::AreFileDescriptorsOpen()) {
    LOG(ERROR) << "Remote debugging pipe file descriptors are not open.";
    return CHROME_RESULT_CODE_UNSUPPORTED_PARAM;
  }
#elif BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
  const bool is_browser = false;
#endif  // !defined(BUILDING_CHROME_RENDERER)

#if BUILDFLAG(IS_WIN)
  // Browser should not be sandboxed.
  if (is_browser && IsSandboxedProcess()) {
    return CHROME_RESULT_CODE_INVALID_SANDBOX_STATE;
  }
#endif

#if BUILDFLAG(IS_MAC)
  // Give the browser process a longer treadmill, since crashes
  // there have more impact.
  ObjcEvilDoers::ZombieEnable(true, is_browser ? 10000 : 1000);
#endif

  content::Profiling::ProcessStarted();

  // Setup tracing sampler profiler as early as possible at startup if needed.
  SetupTracing();

#if BUILDFLAG(IS_WIN)
  v8_crashpad_support::SetUp();
#endif

#if !defined(BUILDING_CHROME_RENDERER)
#if BUILDFLAG(IS_POSIX) || BUILDFLAG(IS_WIN)
  if (HandleVersionSwitches(command_line)) {
    return 0;  // Got a --version switch; exit with a success error code.
  }
#endif  // BUILDFLAG(IS_POSIX) || BUILDFLAG(IS_WIN)

#if BUILDFLAG(IS_POSIX)
  if (HandleCreditsSwitch(command_line)) {
    return 0;  // Got a --credits switch; exit with a success error code.
  }

#if BUILDFLAG(IS_LINUX)
  if (HandleHelpSwitches(command_line)) {
    return 0;  // Got a --help switch; exit with a success error code.
  }
#endif
#endif  // BUILDFLAG(IS_POSIX)

#if BUILDFLAG(IS_WIN)
  // Must do this before any other usage of command line!
  if (HasDeprecatedArguments(command_line.GetCommandLineString())) {
    return 1;
  }

  // HandleVerifier detects and reports incorrect handle manipulations. It
  // tracks handle operations on builds that support DCHECK only.
#if !DCHECK_IS_ON()
  base::win::DisableHandleVerifier();
#endif

  // Check if the browser process is launching elevated, and attempt to
  // automatically de-elevate before process isolation or browser startup.
  if (is_browser) {
    if (auto deelevate_result = MaybeAutoDeElevate(command_line)) {
      return *deelevate_result;
    }
  }

  // Attempt to launch an isolated browser. If this is successful, this browser
  // process becomes the stub, and will terminate after the main browser has
  // terminated, with the exit code from the main browser.
  if (is_browser && chrome::IsIsolationEnabled(&command_line)) {
    base::CommandLine isolated_command_line = command_line;
    // Pass the stub's entry-point QPC delta so the isolated browser uses the
    // stub's initial launch time across all clients (capturing stub DLL load,
    // COM, and elevation service overhead).
    if (exe_entry_point_qpc_delta_.is_positive()) {
      isolated_command_line.AppendSwitchASCII(
          switches::kIsolatedStubStartQpcUs,
          base::NumberToString(exe_entry_point_qpc_delta_.InMicroseconds()));
    }
    const auto isolated_process =
        chrome::IsolatedBrowserProcess::Launch(isolated_command_line);
    // Record the launch result HRESULT so that it can be reported to UMA once
    // metrics reporting has been initialized. If the launch fails, this process
    // falls through to run unisolated and reports the failure HRESULT. If the
    // launch succeeds, this process acts as a stub and exits after WaitForExit
    // without initializing metrics; the isolated child process will report
    // S_OK.
    chrome::SetIsolatedBrowserLaunchResult(isolated_process.error_or(S_OK));
    if (isolated_process.has_value()) {
      // Set the stub process's shutdown priority to a lower value than the
      // default value. The default priority is 0x280, so 0x27E is picked, which
      // is below the 0x27F picked by child processes in `CommonSubprocessInit`.
      // Assigning a lower priority instructs Windows to delay terminating this
      // stub process until all higher priority processes (the isolated browser,
      // and its child processes) have fully completed their shutdown sequence.
      // This ensures the Job Object remains open and the isolated browser is
      // not killed abruptly during OS shutdown.
      ::SetProcessShutdownParameters(0x27E, SHUTDOWN_NORETRY);

      auto exit_code = isolated_process->WaitForExit();
      if (!exit_code.has_value()) {
        return CHROME_RESULT_CODE_INVALID_ISOLATED_BROWSER_PROCESS;
      }

      // A negative exit code indicates the browser crashed, however
      // `content::RunContentProcess` treats negative return code from
      // `BasicStartupComplete` as indicating that startup should continue, so
      // in this case it is best to simply pass the exit code straight back to
      // the shell by terminating immediately.
      if (*exit_code < 0) {
        base::Process::TerminateCurrentProcessImmediately(*exit_code);
      }

      // If the isolated browser requested a relaunch on exit (for instance via
      // chrome://restart or chrome://flags relaunch button), the stub process
      // must launch a new stub process to initiate the restart sequence.
      // Reuses the shared upgrade_util relaunch logic to normalize the
      // executable path (handling in-use updates and old_chrome vs new_chrome),
      // strip transient switches and autostart arguments according to the
      // restart mode, and launch the new stub with force_breakaway_from_job_
      // enabled so it can break away from the current stub's Job Object.
      if (IsRelaunchResultCode(*exit_code)) {
        browser_shutdown::RestartMode restart_mode =
            browser_shutdown::RestartMode::kRestartLastSession;
        if (*exit_code == CHROME_RESULT_CODE_NORMAL_EXIT_RELAUNCH_BACKGROUND) {
          restart_mode = browser_shutdown::RestartMode::kRestartInBackground;
        } else if (*exit_code == CHROME_RESULT_CODE_DOWNGRADE_AND_RELAUNCH ||
                   *exit_code ==
                       CHROME_RESULT_CODE_NORMAL_EXIT_UPGRADE_RELAUNCHED) {
          restart_mode = browser_shutdown::RestartMode::kRestartThisSession;
        }
        base::CommandLine new_cl =
            upgrade_util::GetRelaunchCommandLine(command_line, restart_mode);
        // Feature state cannot be queried this early in browser startup, so
        // hard-code `wait_for_parent` to false. Because the stub already waits
        // until the isolated browser process has fully terminated before
        // reaching this code (via `WaitForExit`), and the stub process itself
        // never opens the user data directory, waiting for the stub's process
        // handle is not strictly necessary here.
        // TODO(crbug.com/526636718): Enable `wait_for_parent` by default once
        // the feature is fully launched.
        upgrade_util::RelaunchChromeBrowser(new_cl,
                                            /*force_breakaway_from_job=*/true,
                                            /*wait_for_parent=*/false);
        return content::RESULT_CODE_NORMAL_EXIT;
      }

      return *exit_code;
    }
  }

#endif  // BUILDFLAG(IS_WIN)
#endif  // !defined(BUILDING_CHROME_RENDERER)

  if (!DidPerformEarlyInitialization()) {
    chrome::RegisterPathProvider();
  }

#if BUILDFLAG(IS_CHROMEOS)
  ash::RegisterPathProvider();
  chromeos::dbus_paths::RegisterPathProvider();
#endif

  ContentSettingsPattern::SetNonWildcardDomainNonPortSchemes(
      GetNonWildcardDomainNonPortSchemes());

// No support for ANDROID yet as DiagnosticsController needs wchar support.
// TODO(gspencer): That's not true anymore, or at least there are no w-string
// references anymore. Not sure if that means this can be enabled on Android or
// not though.  As there is no easily accessible command line on Android, I'm
// not sure this is a big deal.
#if !BUILDFLAG(IS_ANDROID) && !defined(BUILDING_CHROME_RENDERER)
  // If we are in diagnostics mode this is the end of the line: after the
  // diagnostics are run the process will invariably exit.
  if (command_line.HasSwitch(switches::kDiagnostics)) {
    diagnostics::DiagnosticsWriter::FormatType format =
        diagnostics::DiagnosticsWriter::HUMAN;
    if (command_line.HasSwitch(switches::kDiagnosticsFormat)) {
      std::string format_str =
          command_line.GetSwitchValueASCII(switches::kDiagnosticsFormat);
      if (format_str == "machine") {
        format = diagnostics::DiagnosticsWriter::MACHINE;
      } else if (format_str == "log") {
        format = diagnostics::DiagnosticsWriter::LOG;
      } else {
        DUMP_WILL_BE_CHECK_EQ("human", format_str);
      }
    }

    diagnostics::DiagnosticsWriter writer(format);
    int exit_code = diagnostics::DiagnosticsController::GetInstance()->Run(
        command_line, &writer);
    diagnostics::DiagnosticsController::GetInstance()->ClearResults();
    return exit_code;
  }
#endif

#if BUILDFLAG(IS_CHROMEOS)
  // Initialize primary user homedir (in multi-profile session) as it may be
  // passed as a command line switch.
  base::FilePath homedir;
  if (command_line.HasSwitch(ash::switches::kHomedir)) {
    homedir = base::FilePath(
        command_line.GetSwitchValueASCII(ash::switches::kHomedir));
    base::PathService::OverrideAndCreateIfNeeded(base::DIR_HOME, homedir, true,
                                                 false);
  }

  // If we are recovering from a crash on a ChromeOS device, then we will do
  // some recovery using the diagnostics module, and then continue on. We fake
  // up a command line to tell it that we want it to recover, and to preserve
  // the original command line. Note: logging at this point is to /var/log/ui.
  if ((base::SysInfo::IsRunningOnChromeOS() &&
       command_line.HasSwitch(ash::switches::kLoginUser)) ||
      command_line.HasSwitch(switches::kDiagnosticsRecovery)) {
    base::CommandLine interim_command_line(command_line.GetProgram());
    const char* const kSwitchNames[] = {
        switches::kUserDataDir,
    };
    interim_command_line.CopySwitchesFrom(command_line, kSwitchNames);
    interim_command_line.AppendSwitch(switches::kDiagnostics);
    interim_command_line.AppendSwitch(switches::kDiagnosticsRecovery);

    diagnostics::DiagnosticsWriter::FormatType format =
        diagnostics::DiagnosticsWriter::LOG;
    if (command_line.HasSwitch(switches::kDiagnosticsFormat)) {
      std::string format_str =
          command_line.GetSwitchValueASCII(switches::kDiagnosticsFormat);
      if (format_str == "machine") {
        format = diagnostics::DiagnosticsWriter::MACHINE;
      } else if (format_str == "human") {
        format = diagnostics::DiagnosticsWriter::HUMAN;
      } else {
        DUMP_WILL_BE_CHECK_EQ("log", format_str);
      }
    }

    diagnostics::DiagnosticsWriter writer(format);
    int diagnostics_exit_code =
        diagnostics::DiagnosticsController::GetInstance()->Run(command_line,
                                                               &writer);
    if (diagnostics_exit_code) {
      // Diagnostics has failed somehow, so we exit.
      return diagnostics_exit_code;
    }

    // Now we run the actual recovery tasks.
    int recovery_exit_code =
        diagnostics::DiagnosticsController::GetInstance()->RunRecovery(
            command_line, &writer);

    if (recovery_exit_code) {
      // Recovery has failed somehow, so we exit.
      return recovery_exit_code;
    }
  }
#endif

  return std::nullopt;
}

#if BUILDFLAG(IS_MAC)
void ChromeMainDelegate::InitMacCrashReporter(
    const base::CommandLine& command_line,
    const std::string& process_type) {
  // TODO(mark): Right now, InitializeCrashpad() needs to be called after
  // CommandLine::Init(), chrome::RegisterPathProvider(), and
  // InitializeUserDataDir().  Ideally, Crashpad initialization could occur
  // sooner, preferably even before the framework dylib is even loaded, to
  // catch potential early crashes.

  const bool browser_process = process_type.empty();
  const bool install_from_dmg_relauncher_process =
      process_type == switches::kRelauncherProcess &&
      command_line.HasSwitch(switches::kRelauncherProcessDMGDevice);

  const bool initial_client =
      browser_process || install_from_dmg_relauncher_process;

  if (!command_line.HasSwitch(switches::kDisableCrashpadForTesting)) {
    crash_reporter::InitializeCrashpad(initial_client, process_type);

    if (!browser_process) {
      std::string metrics_client_id =
          command_line.GetSwitchValueASCII(switches::kMetricsClientID);
      crash_keys::SetMetricsClientIdFromGUID(metrics_client_id);
    }
  }

  // Mac Chrome is packaged with a main app bundle and a helper app bundle.
  // The main app bundle should only be used for the browser process, so it
  // should never see a --type switch (switches::kProcessType).  Likewise,
  // the helper should always have a --type switch.
  //
  // This check is done this late so there is already a call to
  // base::apple::IsBackgroundOnlyProcess(), so there is no change in
  // startup/initialization order.

  // The helper's Info.plist marks it as a background only app.
  if (base::apple::IsBackgroundOnlyProcess()) {
    CHECK(command_line.HasSwitch(switches::kProcessType) &&
          !process_type.empty())
        << "Helper application requires --type.";
  } else if (base::apple::AmIBundled()) {
    CHECK(!command_line.HasSwitch(switches::kProcessType) &&
          process_type.empty())
        << "Main application forbids --type, saw " << process_type;
  }
}

void ChromeMainDelegate::SetUpInstallerPreferences(
    const base::CommandLine& command_line) {
  const bool uma_setting = command_line.HasSwitch(switches::kEnableUserMetrics);
  const bool default_browser_setting =
      command_line.HasSwitch(switches::kMakeChromeDefault);

  if (uma_setting) {
    crash_reporter::SetUploadConsent(uma_setting);
  }
  if (default_browser_setting) {
    shell_integration::SetAsDefaultBrowser();
  }
}
#endif  // BUILDFLAG(IS_MAC)

void ChromeMainDelegate::PreSandboxStartup() {
  const base::CommandLine& command_line =
      *base::CommandLine::ForCurrentProcess();
  std::string process_type =
      command_line.GetSwitchValueASCII(switches::kProcessType);

#if BUILDFLAG(IS_POSIX)
  ChromeCrashReporterClient::Create();
#endif

#if !defined(BUILDING_CHROME_RENDERER)
  // Initialize the user data dir for any process type that needs it.
  if (chrome::ProcessNeedsProfileDir(process_type)) {
    InitializeUserDataDir(base::CommandLine::ForCurrentProcess());
    if (command_line.HasSwitch(switches::kDisableWebSecurity)) {
      // Initialization can fall back to the default instead of using the
      // requested directory. Compare the effective directories on disk.
      base::FilePath user_data_dir;
      base::FilePath default_user_data_dir;
      if (!base::PathService::Get(chrome::DIR_USER_DATA, &user_data_dir) ||
          !chrome::GetDefaultUserDataDirectory(&default_user_data_dir) ||
          !chrome::IsConfirmedNonDefaultUserDataDirectory(
              user_data_dir, default_user_data_dir)) {
        RemoveDisableWebSecuritySwitch();
      }
    }
  }

  // Register component_updater PathProvider after DIR_USER_DATA overridden by
  // command line flags. Maybe move the chrome PathProvider down here also?
  component_updater::RegisterPathProvider(chrome::DIR_COMPONENTS,
                                          chrome::DIR_USER_DATA);
#else   // !defined(BUILDING_CHROME_RENDERER)
  // Renderers on Windows never require a profile directory.
  CHECK(!chrome::ProcessNeedsProfileDir(process_type));
#endif  // !defined(BUILDING_CHROME_RENDERER)

#if BUILDFLAG(IS_MAC)
  // Must run after InitializeUserDataDir() because InitializeCrashpad()
  // resolves chrome::DIR_USER_DATA via GetCrashMetricsLocation() and
  // GetCollectStatsConsent(), and SetUpInstallerPreferences() may also update
  // upload consent in chrome::DIR_USER_DATA.
  InitMacCrashReporter(command_line, process_type);
  SetUpInstallerPreferences(command_line);
#endif

#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_WIN)
  // Android does InitLogging when library is loaded. Skip here.
  // For windows we call InitLogging when the sandbox is initialized.
  InitLogging(process_type);
#endif

#if BUILDFLAG(IS_WIN)
  // TODO(zturner): Cursors are still stored in chrome.dll. This can be removed
  // once they are merged into resources.pak. See https://crbug.com/40748911.
  ui::SetResourcesDataDLL(CURRENT_MODULE());
#endif

  if (SubprocessNeedsResourceBundle(process_type)) {
    // Initialize ResourceBundle which handles files loaded from external
    // sources.  The language should have been passed in to us from the
    // browser process as a command line flag.
    DUMP_WILL_BE_CHECK(command_line.HasSwitch(switches::kLang) ||
                       process_type == switches::kZygoteProcess ||
                       process_type == switches::kGpuProcess);

    // TODO(markusheintz): The command line flag --lang is actually processed
    // by the CommandLinePrefStore, and made available through the PrefService
    // via the preference prefs::kApplicationLocale. The browser process uses
    // the --lang flag to pass the value of the PrefService in here. Maybe
    // this value could be passed in a different way.
    std::string locale = command_line.GetSwitchValueASCII(switches::kLang);
#if BUILDFLAG(IS_CHROMEOS)
    if (process_type == switches::kZygoteProcess) {
      DUMP_WILL_BE_CHECK(locale.empty());
      // See comment at ReadAppLocale() for why we do this.
      locale = ash::startup_settings_cache::ReadAppLocale();
    }
#endif
#if BUILDFLAG(IS_ANDROID)
    // The renderer sandbox prevents us from accessing our .pak files directly.
    // Therefore file descriptors to the .pak files that we need are passed in
    // at process creation time.
    auto* global_descriptors = base::GlobalDescriptors::GetInstance();
    int pak_fd = global_descriptors->Get(kAndroidMainLocalePakDescriptor);
    base::MemoryMappedFile::Region pak_region =
        global_descriptors->GetRegion(kAndroidMainLocalePakDescriptor);
    ui::ResourceBundle::InitSharedInstanceWithPakFileRegion(base::File(pak_fd),
                                                            pak_region);

    // Load fallback locale .pak file if it exists.
    pak_fd = global_descriptors->MaybeGet(kAndroidFallbackLocalePakDescriptor);
    if (pak_fd != -1) {
      pak_region =
          global_descriptors->GetRegion(kAndroidFallbackLocalePakDescriptor);
      ui::ResourceBundle::GetSharedInstance()
          .LoadAdditionalLocaleDataWithPakFileRegion(base::File(pak_fd),
                                                     pak_region);
    }

    // Define PAK file configurations with their scale factors
    struct {
      int key;
      ui::ResourceScaleFactor scale;
    } pak_configs[] = {
        {kAndroidChrome100PercentPakDescriptor, ui::k100Percent},
        {kAndroidUIResourcesPakDescriptor, ui::k100Percent},
#if BUILDFLAG(ENABLE_HIDPI)
        {kAndroidChrome200PercentPakDescriptor, ui::k200Percent},
#endif
    };

    // Load all configured PAK files
    for (const auto& config : pak_configs) {
      pak_fd = global_descriptors->Get(config.key);
      pak_region = global_descriptors->GetRegion(config.key);
      ui::ResourceBundle::GetSharedInstance().AddDataPackFromFileRegion(
          base::File(pak_fd), pak_region, config.scale);
    }

    // For Android: Native resources for DFMs should only be used by the browser
    // process. Their file descriptors and memory mapped file region are not
    // passed to child processes, and are therefore not loaded here.

    base::i18n::SetDefaultIcuLocale(
        base::i18n::DefaultIcuLocaleSetterKey(),
        base::i18n::GetLanguageTagFromString(locale).value_or(
            base::i18n::GetKnownLanguageTag("en-US")));
    const std::string loaded_locale = locale;
#else
    const std::string loaded_locale =
        ui::ResourceBundle::InitSharedInstanceWithLocale(
            locale, nullptr, ui::ResourceBundle::LOAD_COMMON_RESOURCES);

    base::FilePath resources_pack_path;
    base::PathService::Get(chrome::FILE_RESOURCES_PACK, &resources_pack_path);
    ui::ResourceBundle::GetSharedInstance().AddDataPackFromPath(
        resources_pack_path, ui::kScaleFactorNone);
#if BUILDFLAG(IS_MAC) && BUILDFLAG(ENABLE_WEBUI_GENERATE_CODE_CACHE)
    // Only renderers read the bundled WebUI code cache. The browser maps URLs
    // to resource IDs and never reads the bytes. See
    // tools/code_cache_generator/README.md.
    base::FilePath code_cache_pack_path;
    if (process_type == switches::kRendererProcess &&
        base::PathService::Get(chrome::FILE_WEBUI_CODE_CACHE_PACK,
                               &code_cache_pack_path)) {
      ui::ResourceBundle::GetSharedInstance().AddOptionalDataPackFromPath(
          code_cache_pack_path, ui::kScaleFactorNone);
    }
#endif  // BUILDFLAG(IS_MAC) && BUILDFLAG(ENABLE_WEBUI_GENERATE_CODE_CACHE)
#endif  // BUILDFLAG(IS_ANDROID)
    CHECK(!loaded_locale.empty()) << "Locale could not be found for " << locale;
  }

#if BUILDFLAG(IS_POSIX) && !BUILDFLAG(IS_MAC)
  // Zygote needs to call InitCrashReporter() in RunZygote().
  if (process_type != switches::kZygoteProcess &&
      !command_line.HasSwitch(switches::kDisableCrashpadForTesting)) {
    if (command_line.HasSwitch(switches::kPreCrashpadCrashTest)) {
      // Crash for the purposes of testing the handling of crashes that happen
      // before crashpad is initialized. Please leave this check immediately
      // before the crashpad initialization; the amount of memory used at this
      // point is important to the test.
      base::ImmediateCrash();
    }
#if BUILDFLAG(IS_ANDROID)
    crash_reporter::InitializeCrashpad(process_type.empty(), process_type);
    if (process_type.empty()) {
      base::android::InitJavaExceptionReporter();
      UninstallPureJavaExceptionHandler();
    } else {
      base::android::InitJavaExceptionReporterForChildProcess();
    }
#else
    crash_reporter::InitializeCrashpad(process_type.empty(), process_type);
    crash_reporter::SetFirstChanceExceptionHandler(
        v8::TryHandleWebAssemblyTrapPosix);
#endif  // BUILDFLAG(IS_ANDROID)
  }
#if BUILDFLAG(IS_LINUX)
  else if (process_type.empty() &&
           command_line.HasSwitch(switches::kDisableCrashpadForTesting)) {
    // Populate the Linux distro cache while blocking I/O is still allowed,
    // matching what Crashpad initialization normally does so UI-thread callers
    // like ObsoleteSystem::IsObsoleteNowOrSoon() do not hit blocking DCHECKs.
    base::GetLinuxDistro();
  }
#endif  // BUILDFLAG(IS_LINUX)
#endif  // BUILDFLAG(IS_POSIX) && !BUILDFLAG(IS_MAC)

#if BUILDFLAG(IS_ANDROID)
  CHECK_EQ(base::android::GetLibraryProcessType(),
           process_type.empty() ? base::android::PROCESS_BROWSER
                                : base::android::PROCESS_CHILD);
#endif  // BUILDFLAG(IS_ANDROID)

  // After all the platform Breakpads have been initialized, store the command
  // line for crash reporting.
  crash_keys::SetCrashKeysFromCommandLine(command_line);

#if BUILDFLAG(ENABLE_PDF) && !defined(BUILDING_CHROME_RENDERER)
  MaybePatchGdiGetFontData();
#endif  // BUILDFLAG(ENABLE_PDF) && !defined(BUILDING_CHROME_RENDERER)

#if BUILDFLAG(IS_OZONE) && !defined(BUILDING_CHROME_RENDERER)
  if (process_type.empty()) {
    // Initialize Ozone platform and add required feature flags as per
    // platform's properties.
#if BUILDFLAG(IS_LINUX)
    ui::SetOzonePlatformForLinuxIfNeeded(
        *base::CommandLine::ForCurrentProcess());
#endif
    ui::OzonePlatform::PreSandboxStartup();
  }
#endif  // BUILDFLAG(IS_OZONE) && !defined(BUILDING_CHROME_RENDERER)
}

void ChromeMainDelegate::SandboxInitialized(InvokedIn invoked_in) {
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_WIN)
  const std::string process_type =
      base::CommandLine::ForCurrentProcess()->GetSwitchValueASCII(
          switches::kProcessType);
#endif
  // Note: If you are adding a new process type below, be sure to adjust the
  // AdjustLinuxOOMScore function too.
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
  AdjustLinuxOOMScore(process_type);
#endif
#if BUILDFLAG(IS_WIN)
  InitLogging(process_type);
  SuppressWindowsErrorDialogs();
#endif

  // If this is a browser process, initialize the persistent histograms system
  // unless headless mode is in effect. This is done as soon as possible to
  // ensure metrics collection coverage. Note: this is done before field trial
  // initialization, so the values of `kPersistentHistogramsFeature` and
  // `kPersistentHistogramsStorage` will not be used. Persist histograms to a
  // memory-mapped file, except in fast test builds where local memory is used.
#if !defined(BUILDING_CHROME_RENDERER)
  const InvokedInBrowserProcess* invoked_in_browser =
      std::get_if<InvokedInBrowserProcess>(&invoked_in);
  if (invoked_in_browser && !headless::IsHeadlessMode()) {
    base::FilePath metrics_dir;
    if (base::PathService::Get(chrome::DIR_USER_DATA, &metrics_dir)) {
#if BUILDFLAG(IS_ANDROID)
      // Enroll Chrome in the client-side field trial for unconditional
      // persistent histograms. This is done here to explicitly exclude WebView.
      metrics::android_unconditional_persistent_histograms_field_trial::
          EnrollClient();
#endif

      const std::string_view storage =
          ShouldUseLocalMemoryForPersistentHistograms(*invoked_in_browser)
              ? kPersistentHistogramStorageLocalMemory
              : kPersistentHistogramStorageMappedFile;
      InstantiatePersistentHistograms(metrics_dir,
                                      /*persistent_histograms_enabled=*/true,
                                      storage);
    } else {
      DUMP_WILL_BE_NOTREACHED();
    }
  }
#endif  // !defined(BUILDING_CHROME_RENDERER)
}

#if BUILDFLAG(IS_MAC)
int NoOpMain(content::MainFunctionParams main_parameters) {
  return 0;
}
#endif

std::variant<int, content::MainFunctionParams> ChromeMainDelegate::RunProcess(
    const std::string& process_type,
    content::MainFunctionParams main_function_params) {
#if BUILDFLAG(IS_ANDROID)
  NOTREACHED();  // Android provides a subclass and shares no codehere.
#else

#if BUILDFLAG(IS_MAC)
  static const MainFunction kMainFunctions[] = {
      {switches::kRelauncherProcess, mac_relauncher::internal::RelauncherMain},
      {switches::kCodeSignCloneCleanupProcess,
       code_sign_clone_manager::internal::ChromeCodeSignCloneCleanupMain},
      {switches::kNoOpForTestingProcess, NoOpMain},
  };

  for (const MainFunction& main_function : kMainFunctions) {
    if (process_type == main_function.name) {
      return main_function.function(std::move(main_function_params));
    }
  }
#endif  // BUILDFLAG(IS_MAC)

  return std::move(main_function_params);
#endif  // !BUILDFLAG(IS_ANDROID)
}

void ChromeMainDelegate::ProcessExiting(const std::string& process_type) {
#if !defined(BUILDING_CHROME_RENDERER)
  // If not already set, set the shutdown type to be a clean process exit
  // |kProcessExit|. These browser process shutdowns are clean shutdowns and
  // their shutdown type must differ from |kNotValid|. If the shutdown type was
  // already set (a.k.a closing window, end-session), this statement is a no-op.
  if (process_type.empty()) {
    browser_shutdown::OnShutdownStarting(
        browser_shutdown::ShutdownType::kOtherExit);
  }

#if BUILDFLAG(ENABLE_PROCESS_SINGLETON)
  ChromeProcessSingleton::DeleteInstance();
#endif  // BUILDFLAG(ENABLE_PROCESS_SINGLETON)
#endif  // !defined(BUILDING_CHROME_RENDERER)

  if (SubprocessNeedsResourceBundle(process_type)) {
    ui::ResourceBundle::CleanupSharedInstance();
  }
#if !BUILDFLAG(IS_ANDROID)
  logging::CleanupChromeLogging();
#else
  // Android doesn't use InitChromeLogging, so we close the log file manually.
  logging::CloseLogFile();
#endif  // !BUILDFLAG(IS_ANDROID)
}

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
void ChromeMainDelegate::ZygoteStarting(
    std::vector<std::unique_ptr<content::ZygoteForkDelegate>>* delegates) {}

void ChromeMainDelegate::ZygoteForked() {
  // Set up tracing for processes forked off a zygote.
  SetupTracing();

#if !defined(BUILDING_CHROME_RENDERER)
  content::Profiling::ProcessStarted();
  if (content::Profiling::BeingProfiled()) {
    base::debug::RestartProfilingAfterFork();
    SetUpProfilingShutdownHandler();
  }
#endif  // !defined(BUILDING_CHROME_RENDERER)

  // Needs to be called after we have chrome::DIR_USER_DATA.  BrowserMain sets
  // this up for the browser process in a different manner.
  const base::CommandLine* command_line =
      base::CommandLine::ForCurrentProcess();
  if (!command_line->HasSwitch(switches::kDisableCrashpadForTesting)) {
    std::string process_type =
        command_line->GetSwitchValueASCII(switches::kProcessType);
    crash_reporter::InitializeCrashpad(false, process_type);
    crash_reporter::SetFirstChanceExceptionHandler(
        v8::TryHandleWebAssemblyTrapPosix);
  }

  // Reset the command line for the newly spawned process.
  crash_keys::SetCrashKeysFromCommandLine(*command_line);
}

#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)

content::ContentClient* ChromeMainDelegate::CreateContentClient() {
  return &chrome_content_client_;
}

content::ContentBrowserClient*
ChromeMainDelegate::CreateContentBrowserClient() {
#if !defined(BUILDING_CHROME_RENDERER)
#if BUILDFLAG(IS_WIN)
  chrome_content_browser_client_ = std::make_unique<ChromeContentBrowserClient>(
      launched_from_main_dll_loader_);
#else
  chrome_content_browser_client_ =
      std::make_unique<ChromeContentBrowserClient>();
#endif
#if !BUILDFLAG(IS_ANDROID)
  // Android does this in `ChromeMainDelegateAndroid::PreSandboxStartup`.
  CHECK(sampling_profiler_);
  chrome_content_browser_client_->SetSamplingProfiler(
      std::move(sampling_profiler_));
#endif  // !BUILDFLAG(IS_ANDROID)
  return chrome_content_browser_client_.get();
#else   // !defined(BUILDING_CHROME_RENDERER)
  // Renderers do not create a ContentBrowserClient.
  NOTREACHED();
#endif  // !defined(BUILDING_CHROME_RENDERER)
}

content::ContentGpuClient* ChromeMainDelegate::CreateContentGpuClient() {
#if !defined(BUILDING_CHROME_RENDERER)
  return g_chrome_content_gpu_client.Pointer();
#else   // !defined(BUILDING_CHROME_RENDERER)
  // Renderers do not create a ContentGpuClient.
  NOTREACHED();
#endif  // !defined(BUILDING_CHROME_RENDERER)
}

content::ContentRendererClient*
ChromeMainDelegate::CreateContentRendererClient() {
  return g_chrome_content_renderer_client.Pointer();
}

content::ContentUtilityClient*
ChromeMainDelegate::CreateContentUtilityClient() {
#if !defined(BUILDING_CHROME_RENDERER)
  chrome_content_utility_client_ =
      std::make_unique<ChromeContentUtilityClient>();
  return chrome_content_utility_client_.get();
#else   // !defined(BUILDING_CHROME_RENDERER)
  // Renderers do not create a ContentUtilityClient.
  NOTREACHED();
#endif  // !defined(BUILDING_CHROME_RENDERER)
}

std::optional<int> ChromeMainDelegate::PreBrowserMain() {
#if !defined(BUILDING_CHROME_RENDERER)
  std::optional<int> exit_code = content::ContentMainDelegate::PreBrowserMain();
  if (exit_code.has_value()) {
    return exit_code;
  }

#if BUILDFLAG(ENABLE_EXTENSIONS)
  const base::CommandLine& command_line =
      *base::CommandLine::ForCurrentProcess();
  std::optional<int> pack_extension_exit_code =
      HandlePackExtensionSwitches(command_line);
  if (pack_extension_exit_code.has_value()) {
    return pack_extension_exit_code;  // Got a --pack-extension switch; exit.
  }
#endif

#if BUILDFLAG(IS_MAC)
  // Tell Cocoa to finish its initialization, which we want to do manually
  // instead of calling NSApplicationMain(). The primary reason is that NSAM()
  // never returns, which would leave all the objects currently on the stack
  // in scoped_ptrs hanging and never cleaned up. We then load the main nib
  // directly. The main event loop is run from common code using the
  // MessageLoop API, which works out ok for us because it's a wrapper around
  // CFRunLoop.

  // Initialize NSApplication using the custom subclass.
  chrome_browser_application_mac::RegisterBrowserCrApp();

  if (l10n_util::GetLocaleOverride().empty()) {
    // The browser process only wants to support the language Cocoa will use,
    // so force the app locale to be overridden with that value. This must
    // happen before the ResourceBundle is loaded, which happens in
    // ChromeBrowserMainParts::PreEarlyInitialization().
    // Don't do this if the locale is already set, which is done by integration
    // tests to ensure tests always run with the same locale.
    l10n_util::OverrideLocaleWithCocoaLocale();
  }
#endif

#if BUILDFLAG(IS_WIN)
  // Register callback to handle resource exhaustion.
  base::win::SetOnResourceExhaustedFunction(
      headless::IsHeadlessMode() ? &OnResourceExhaustedForHeadless
                                 : &OnResourceExhausted);

  if (IsExtensionPointDisableSet()) {
    sandbox::SandboxFactory::GetBrokerServices()->SetStartingMitigations(
        sandbox::MITIGATION_EXTENSION_POINT_DISABLE);
  }
#endif

  // Do not interrupt startup.
  return std::nullopt;
#else   // !defined(BUILDING_CHROME_RENDERER)
  // Renderers do not run PreBrowserMain.
  NOTREACHED();
#endif  // !defined(BUILDING_CHROME_RENDERER)
}

void ChromeMainDelegate::InitializeMemorySystem() {
  const base::CommandLine* const command_line =
      base::CommandLine::ForCurrentProcess();
  const std::string process_type =
      command_line->GetSwitchValueASCII(switches::kProcessType);
  const bool is_browser_process = process_type.empty();
  const bool gwp_asan_boost_sampling = is_browser_process || IsCanaryDev();
  const memory_system::DispatcherParameters::AllocationTraceRecorderInclusion
      allocation_recorder_inclusion =
          is_browser_process ? memory_system::DispatcherParameters::
                                   AllocationTraceRecorderInclusion::kDynamic
                             : memory_system::DispatcherParameters::
                                   AllocationTraceRecorderInclusion::kIgnore;

  memory_system::Initializer initializer;
  if (EXPENSIVE_TEST_LOGIC_IS_ON() ||
      !command_line->HasSwitch(switches::kTestType)) {
    initializer.SetGwpAsanParameters(gwp_asan_boost_sampling, process_type);
  }
  initializer
      .SetProfilingClientParameters(chrome::GetChannel(),
                                    GetProfilerProcessType(*command_line))
      .SetDispatcherParameters(memory_system::DispatcherParameters::
                                   PoissonAllocationSamplerInclusion::kEnforce,
                               allocation_recorder_inclusion, process_type)
      .Initialize(memory_system_);
}

bool ChromeMainDelegate::DidPerformEarlyInitialization() {
#if BUILDFLAG(IS_ANDROID)
  // Local State, the ThreadPool, and BrowserTaskExecutor already exist, even if
  // the FeatureList itself might not yet. PostEarlyInitialization() creates
  // the FeatureList if needed.
  return variations::android::DidInitLocalStateEarly();
#else
  return false;
#endif
}
