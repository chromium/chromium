// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/chrome_browser_main_win.h"

#include "base/base_switches.h"
#include "base/command_line.h"
#include "base/strings/utf_string_conversions.h"
#include "chrome/browser/about_flags.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/common/win/launch_switches.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/testing_pref_service.h"
#include "components/webui/flags/feature_entry_macros.h"
#include "components/webui/flags/flags_ui_pref_names.h"
#include "components/webui/flags/flags_ui_switches.h"
#include "components/webui/flags/pref_service_flags_storage.h"
#include "testing/gtest/include/gtest/gtest.h"

// Test GetRestartCommandLine function behavior. It should remove the program at
// the beginning of the command line, and any non-switch args, since the
// intention is to restore the session, by adding --restore-last-session. It
// should also remove any flags within the flag sentinels, and the sentinels
// themselves.
TEST(ChromeBrowserMainWinTest, GetRestartCommand) {
  base::FilePath chrome_path(L"chrome.exe");
  base::CommandLine simple_command_line(chrome_path);

  // Simple command line with just the program.
  const base::CommandLine::StringType kNoArgsResult =
      L" --restore-last-session --restart";
  base::CommandLine restart_command_line =
      ChromeBrowserMainPartsWin::GetRestartCommandLine(simple_command_line);
  EXPECT_EQ(restart_command_line.GetCommandLineString(), kNoArgsResult);

  // Command line with a url argument - url should be removed.
  base::CommandLine url_command_line(chrome_path);
  url_command_line.AppendArg("https://www.example.com");
  restart_command_line =
      ChromeBrowserMainPartsWin::GetRestartCommandLine(url_command_line);
  EXPECT_EQ(restart_command_line.GetCommandLineString(), kNoArgsResult);

  // Command line with a retained switch.
  const std::string kRetainedSwitch = "--enable-sandbox-audio";
  const base::CommandLine::StringType kRetainedSwitchResult =
      L" --enable-sandbox-audio --restore-last-session --restart";
  base::CommandLine retained_switch_command_line(chrome_path);
  retained_switch_command_line.AppendSwitch(kRetainedSwitch);
  restart_command_line = ChromeBrowserMainPartsWin::GetRestartCommandLine(
      retained_switch_command_line);
  EXPECT_EQ(restart_command_line.GetCommandLineString(), kRetainedSwitchResult);

  // Command line with switches that should be stripped on restart (such as
  // --from-installer, --isolated, and one-off initial launch switches) so that
  // a restarted browser launches through the normal stub flow rather than
  // carrying over single-launch state.
  base::CommandLine stripped_switch_command_line(chrome_path);
  stripped_switch_command_line.AppendSwitch(switches::kFocus);
  stripped_switch_command_line.AppendSwitch(switches::kFromInstaller);
  stripped_switch_command_line.AppendSwitch(switches::kIsolated);
  stripped_switch_command_line.AppendSwitchASCII(
      switches::kNotificationLaunchId, "toast-1");
  stripped_switch_command_line.AppendSwitch(switches::kOmniboxEverywhere);
  stripped_switch_command_line.AppendSwitch(switches::kSilentLaunch);
  stripped_switch_command_line.AppendSwitch(switches::kStartupForegroundLaunch);
  restart_command_line = ChromeBrowserMainPartsWin::GetRestartCommandLine(
      stripped_switch_command_line);
  EXPECT_EQ(restart_command_line.GetCommandLineString(), kNoArgsResult);

  // Command line with flag switches.
  base::CommandLine experiments_command_line(chrome_path);
  // Add an --enable-features flag outside the flag sentinels, as if the user or
  // admin had added it. It should be retained, because Chrome won't add it
  // automatically.
  experiments_command_line.AppendSwitchASCII(switches::kEnableFeatures, "Exp2");
  experiments_command_line.AppendSwitch("enable-foo");
  experiments_command_line.AppendSwitch("--enable-sandbox-audio");

  // Setup the feature infrastructure so that ConvertFlagsToSwitches works.
  TestingPrefServiceSimple prefs;
  flags_ui::PrefServiceFlagsStorage flags_storage(&prefs);
  prefs.registry()->RegisterListPref(flags_ui::prefs::kAboutFlagsEntries);
  prefs.registry()->RegisterDictionaryPref(
      flags_ui::prefs::kAboutFlagsOriginLists);
  const char kExperimentName[] = "exp-flag";
  about_flags::testing::ScopedFeatureEntries scoped_feature_entries(
      {{kExperimentName, "Exp", "description", static_cast<unsigned short>(-1),
        ORIGIN_LIST_VALUE_TYPE("flag-switch", "")}});
  about_flags::SetFeatureEntryEnabled(&flags_storage, kExperimentName,
                                      /*enable=*/true);
  about_flags::GetCurrentFlagsState()->ConvertFlagsToSwitches(
      &flags_storage, &experiments_command_line, flags_ui::kAddSentinels,
      switches::kEnableFeatures, switches::kDisableFeatures);
  // Check that ConvertFlagsToSwitches added the start sentinel.
  ASSERT_TRUE(
      experiments_command_line.HasSwitch(::switches::kFlagSwitchesBegin));
  ASSERT_EQ(
      experiments_command_line.GetCommandLineString(),
      L"chrome.exe --enable-features=Exp2 --enable-foo --enable-sandbox-audio"
      L" --flag-switches-begin --flag-switch --flag-switches-end");
  // Check that the args and flag switches and sentinels are removed.
  restart_command_line = ChromeBrowserMainPartsWin::GetRestartCommandLine(
      experiments_command_line);
  EXPECT_EQ(restart_command_line.GetCommandLineString(),
            L" --enable-features=Exp2 --enable-foo"
            L" --enable-sandbox-audio"
            L" --restore-last-session --restart");
}

// Test RegisterApplicationRestart to make sure there are no crashes.
TEST(ChromeBrowserMainWinTest, RegisterRestart) {
  const base::CommandLine command_line = base::CommandLine::FromString(
      L"chrome.exe --enable-features=Exp2 --enable-foo -- "
      L"http://www.chromium.org");
  ChromeBrowserMainPartsWin::RegisterApplicationRestart(command_line);
}

TEST(ChromeBrowserMainWinTest, FilterRendezvousCommandLine_AllowedSwitches) {
  base::CommandLine input(base::FilePath(L"chrome.exe"));
  for (const char* switch_name : chrome::kAllowedRendezvousSwitches) {
    input.AppendSwitchASCII(switch_name, "test-value");
  }

  const base::CommandLine filtered =
      ChromeBrowserMainPartsWin::FilterRendezvousCommandLine(input);

  EXPECT_EQ(filtered.GetProgram(), base::FilePath(L"chrome.exe"));
  for (const char* switch_name : chrome::kAllowedRendezvousSwitches) {
    EXPECT_TRUE(filtered.HasSwitch(switch_name)) << switch_name;
    EXPECT_EQ(filtered.GetSwitchValueASCII(switch_name), "test-value")
        << switch_name;
  }
  EXPECT_FALSE(filtered.HasSwitch(switches::kSourceSingleArgument));
  EXPECT_TRUE(filtered.GetArgs().empty());
}

TEST(ChromeBrowserMainWinTest,
     FilterRendezvousCommandLine_DropsDisallowedAndColdStartSwitches) {
  base::CommandLine input(base::FilePath(L"chrome.exe"));
  input.AppendSwitchASCII(switches::kProfileDirectory, "Profile 1");
  input.AppendSwitchASCII(switches::kAppId, "abcdef");
  input.AppendSwitchASCII(switches::kAppLaunchUrlForShortcutsMenuItem,
                          "https://app.example.com/action");
  input.AppendSwitch(switches::kIgnoreProfileDirectoryIfNotExists);

  // Cold-start-only switches must be stripped on rendezvous.
  for (const char* switch_name : chrome::kAllowedColdStartSwitches) {
    input.AppendSwitchASCII(switch_name, "cold-start-value");
  }

  // Disallowed / security-sensitive switches must be stripped.
  input.AppendSwitchASCII("load-apps", "C:\\evil\\app");
  input.AppendSwitchASCII("load-and-launch-app", "C:\\evil\\app");
  input.AppendSwitchASCII(switches::kDumpBrowserHistograms, "C:\\out.json");
  input.AppendSwitchASCII(switches::kListApps, "C:\\apps.json");
  input.AppendSwitchASCII(switches::kFocusResultFile, "C:\\focus.json");
  input.AppendSwitchASCII(switches::kUserDataDir, "C:\\evil\\profile");
  input.AppendSwitchASCII("remote-debugging-port", "9222");
  input.AppendSwitchASCII("log-file", "C:\\evil.log");
  input.AppendSwitch("enable-logging");
  input.AppendSwitch(switches::kIsolated);

  const base::CommandLine filtered =
      ChromeBrowserMainPartsWin::FilterRendezvousCommandLine(input);

  EXPECT_EQ(filtered.GetSwitchValueASCII(switches::kProfileDirectory),
            "Profile 1");
  EXPECT_EQ(filtered.GetSwitchValueASCII(switches::kAppId), "abcdef");
  EXPECT_EQ(
      filtered.GetSwitchValueASCII(switches::kAppLaunchUrlForShortcutsMenuItem),
      "https://app.example.com/action");
  EXPECT_TRUE(filtered.HasSwitch(switches::kIgnoreProfileDirectoryIfNotExists));

  for (const char* switch_name : chrome::kAllowedColdStartSwitches) {
    EXPECT_FALSE(filtered.HasSwitch(switch_name)) << switch_name;
  }

  EXPECT_FALSE(filtered.HasSwitch("load-apps"));
  EXPECT_FALSE(filtered.HasSwitch("load-and-launch-app"));
  EXPECT_FALSE(filtered.HasSwitch(switches::kDumpBrowserHistograms));
  EXPECT_FALSE(filtered.HasSwitch(switches::kListApps));
  EXPECT_FALSE(filtered.HasSwitch(switches::kFocusResultFile));
  EXPECT_FALSE(filtered.HasSwitch(switches::kUserDataDir));
  EXPECT_FALSE(filtered.HasSwitch("remote-debugging-port"));
  EXPECT_FALSE(filtered.HasSwitch("log-file"));
  EXPECT_FALSE(filtered.HasSwitch("enable-logging"));
  EXPECT_FALSE(filtered.HasSwitch(switches::kIsolated));
}

TEST(ChromeBrowserMainWinTest,
     FilterRendezvousCommandLine_SingleArgumentShellLaunch) {
  // Simulates a ShellExecute launch arriving over fast-notify with spaces,
  // quotes, and smuggled switches both before and after `--single-argument`.
  const base::CommandLine input = base::CommandLine::FromString(
      L"chrome.exe --profile-directory=\"Profile 1\" "
      L"--load-apps=C:\\evil\\app "
      L"--single-argument https://example.com/oauth?scope=a b \"quoted\" "
      L"--load-apps=C:\\smuggled --user-data-dir=C:\\evil");
  ASSERT_TRUE(input.HasSingleArgumentSwitch());

  const base::CommandLine filtered =
      ChromeBrowserMainPartsWin::FilterRendezvousCommandLine(input);

  EXPECT_EQ(filtered.GetSwitchValueASCII(switches::kProfileDirectory),
            "Profile 1");
  EXPECT_TRUE(filtered.HasSwitch(switches::kSourceSingleArgument));
  EXPECT_FALSE(filtered.HasSingleArgumentSwitch());
  EXPECT_FALSE(filtered.HasSwitch("load-apps"));
  EXPECT_FALSE(filtered.HasSwitch(switches::kUserDataDir));

  const base::CommandLine::StringVector expected_args = {
      L"https://example.com/oauth?scope=a b \"quoted\" "
      L"--load-apps=C:\\smuggled --user-data-dir=C:\\evil"};
  EXPECT_EQ(filtered.GetArgs(), expected_args);

  // Re-parsing the filtered command line must not interpret anything inside
  // the single argument as a switch.
  const base::CommandLine reparsed =
      base::CommandLine::FromString(filtered.GetCommandLineString());
  EXPECT_FALSE(reparsed.HasSwitch("load-apps"));
  EXPECT_FALSE(reparsed.HasSwitch(switches::kUserDataDir));
  EXPECT_TRUE(reparsed.HasSwitch(switches::kSourceSingleArgument));
  EXPECT_EQ(reparsed.GetArgs(), expected_args);
}

TEST(ChromeBrowserMainWinTest,
     FilterRendezvousCommandLine_ForwardedSourceSingleArgument) {
  // Simulates a command line forwarded from a second process whose cold-start
  // command-line builder already converted `--single-argument` into
  // `--source-single-argument` and placed the arg after `--`.
  const base::CommandLine input = base::CommandLine::FromString(
      L"chrome.exe --isolated --source-single-argument "
      L"--profile-directory=\"Profile 2\" -- \"https://example.com/a b\"");
  ASSERT_FALSE(input.HasSingleArgumentSwitch());
  ASSERT_TRUE(input.HasSwitch(switches::kSourceSingleArgument));

  const base::CommandLine filtered =
      ChromeBrowserMainPartsWin::FilterRendezvousCommandLine(input);

  EXPECT_FALSE(filtered.HasSwitch(switches::kIsolated));
  EXPECT_TRUE(filtered.HasSwitch(switches::kSourceSingleArgument));
  EXPECT_EQ(filtered.GetSwitchValueASCII(switches::kProfileDirectory),
            "Profile 2");
  const base::CommandLine::StringVector expected_args = {
      L"https://example.com/a b"};
  EXPECT_EQ(filtered.GetArgs(), expected_args);
}

TEST(ChromeBrowserMainWinTest,
     FilterRendezvousCommandLine_PositionalArgsBehindSwitchTerminator) {
  const base::CommandLine input = base::CommandLine::FromString(
      L"chrome.exe --load-apps=C:\\evil arg1 \"arg 2\" "
      L"-- --load-apps=C:\\smuggled /load-apps=C:\\smuggled2 --");

  const base::CommandLine filtered =
      ChromeBrowserMainPartsWin::FilterRendezvousCommandLine(input);

  EXPECT_FALSE(filtered.HasSwitch("load-apps"));
  const base::CommandLine::StringVector expected_args = {
      L"arg1", L"arg 2", L"--load-apps=C:\\smuggled",
      L"/load-apps=C:\\smuggled2", L"--"};
  EXPECT_EQ(filtered.GetArgs(), expected_args);

  // Verify neither `AppendArguments()` nor string re-parsing can turn the
  // switch-like positional args into switches.
  base::CommandLine appended(base::FilePath(L"chrome.exe"));
  appended.AppendArguments(filtered, /*include_program=*/false);
  EXPECT_FALSE(appended.HasSwitch("load-apps"));
  EXPECT_EQ(appended.GetArgs(), expected_args);

  const base::CommandLine reparsed =
      base::CommandLine::FromString(filtered.GetCommandLineString());
  EXPECT_FALSE(reparsed.HasSwitch("load-apps"));
  EXPECT_EQ(reparsed.GetArgs(), expected_args);
}
