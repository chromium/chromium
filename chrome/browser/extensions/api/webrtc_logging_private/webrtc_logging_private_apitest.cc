// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <optional>
#include <string>
#include <utility>

#include "base/command_line.h"
#include "base/json/json_writer.h"
#include "base/strings/pattern.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/extensions/api/webrtc_logging_private/webrtc_logging_private_api.h"
#include "chrome/browser/extensions/extension_apitest.h"
#include "chrome/browser/extensions/extension_tab_util.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/chrome_switches.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "extensions/browser/api/constants.h"
#include "extensions/browser/api_test_utils.h"
#include "extensions/buildflags/buildflags.h"
#include "extensions/common/extension_builder.h"
#include "url/origin.h"

static_assert(BUILDFLAG(ENABLE_EXTENSIONS_CORE));

using extensions::Extension;
using extensions::WebrtcLoggingPrivateStartAudioDebugRecordingsFunction;
using extensions::WebrtcLoggingPrivateStartRtpDumpFunction;
using extensions::WebrtcLoggingPrivateStopAudioDebugRecordingsFunction;
using extensions::WebrtcLoggingPrivateStopRtpDumpFunction;

namespace utils = extensions::api_test_utils;

namespace {

std::string ParamsToString(const base::ListValue& parameters) {
  std::optional<std::string> parameters_string = base::WriteJson(parameters);
  EXPECT_TRUE(parameters_string.has_value());
  return parameters_string.value_or("");
}

class WebrtcLoggingPrivateApiTest : public extensions::ExtensionApiTest {
 protected:
  void SetUpOnMainThread() override {
    ExtensionApiTest::SetUpOnMainThread();
    extension_ = extensions::ExtensionBuilder("Test").Build();
#if BUILDFLAG(IS_ANDROID)
    auto* web_contents = GetActiveWebContents();
    // Android's default blank page doesn't have a renderer process, so navigate
    // to a URL that has one.
    ASSERT_TRUE(NavigateToURL(web_contents, GURL("chrome://version")));
#endif
  }

  template <typename T>
  scoped_refptr<T> CreateFunction() {
    scoped_refptr<T> function(new T());
    function->set_extension(extension_.get());
    function->set_has_callback(true);
    return function;
  }

  Profile* GetProfile() {
    return Profile::FromBrowserContext(
        GetActiveWebContents()->GetBrowserContext());
  }

  void AppendTabIdAndUrl(base::ListValue& parameters) {
    base::DictValue request_info;
    request_info.Set("tabId", extensions::ExtensionTabUtil::GetTabId(
                                  GetActiveWebContents()));
    parameters.Append(std::move(request_info));
    parameters.Append(GetActiveWebContents()
                          ->GetLastCommittedURL()
                          .DeprecatedGetOriginAsURL()
                          .spec());
  }

  // This function implicitly expects the function to succeed (test failure
  // initiated otherwise).
  // Returns the value (NOT whether it had succeeded or failed).
  template <typename Function>
  std::optional<base::Value> RunFunction(const base::ListValue& parameters) {
    scoped_refptr<Function> function(CreateFunction<Function>());
    std::optional<base::Value> result = utils::RunFunctionAndReturnSingleResult(
        function.get(), ParamsToString(parameters), GetProfile());
    return result;
  }

  template <typename Function>
  void RunFunctionAndExpectError(const base::ListValue& parameters,
                                 const std::string& expected_error) {
    CHECK(!expected_error.empty(), base::NotFatalUntil::M161);
    scoped_refptr<Function> function(CreateFunction<Function>());
    const std::string error_message = utils::RunFunctionAndReturnError(
        function.get(), ParamsToString(parameters), GetProfile());
    // Use MatchPattern() for errors like "No tab with id: 415777923."
    EXPECT_TRUE(base::MatchPattern(error_message, expected_error))
        << error_message;
  }

  // Starts an RTP dump for `incoming` and/or `outgoing` packets.
  // Implicitly expects the function to succeed (test failure initiated
  // otherwise). Returns whether the callback result matches expectation (no
  // value returned).
  [[nodiscard]] bool StartRtpDump(bool incoming, bool outgoing) {
    base::ListValue params;
    AppendTabIdAndUrl(params);
    params.Append(incoming);
    params.Append(outgoing);
    constexpr bool value_expected = false;
    std::optional<base::Value> value =
        RunFunction<WebrtcLoggingPrivateStartRtpDumpFunction>(params);
    return value_expected == value.has_value();
  }

  // Stops an RTP dump for `incoming` and/or `outgoing` packets.
  // Implicitly expects the function to succeed (test failure initiated
  // otherwise). Returns whether the callback result matches expectation (no
  // value returned).
  [[nodiscard]] bool StopRtpDump(bool incoming, bool outgoing) {
    base::ListValue params;
    AppendTabIdAndUrl(params);
    params.Append(incoming);
    params.Append(outgoing);
    constexpr bool value_expected = false;
    std::optional<base::Value> value =
        RunFunction<WebrtcLoggingPrivateStopRtpDumpFunction>(params);
    return value_expected == value.has_value();
  }

  // Starts audio debug recordings for `seconds` (or until manually stopped if
  // 0). Implicitly expects the function to succeed (test failure initiated
  // otherwise). Returns whether the callback result matches expectation (a
  // RecordingInfo value is returned).
  [[nodiscard]] bool StartAudioDebugRecordings(int seconds) {
    base::ListValue params;
    AppendTabIdAndUrl(params);
    params.Append(seconds);
    constexpr bool value_expected = true;
    std::optional<base::Value> value =
        RunFunction<WebrtcLoggingPrivateStartAudioDebugRecordingsFunction>(
            params);
    return value_expected == value.has_value();
  }

  // Stops audio debug recordings.
  // Implicitly expects the function to succeed (test failure initiated
  // otherwise). Returns whether the callback result matches expectation (a
  // RecordingInfo value is returned).
  [[nodiscard]] bool StopAudioDebugRecordings() {
    base::ListValue params;
    AppendTabIdAndUrl(params);
    constexpr bool value_expected = true;
    std::optional<base::Value> value =
        RunFunction<WebrtcLoggingPrivateStopAudioDebugRecordingsFunction>(
            params);
    return value_expected == value.has_value();
  }

  scoped_refptr<const Extension> extension_;
};

}  // namespace

// A function dispatched in the on-the-record profile without incognito access
// must not resolve a tab that lives in the incognito profile.
IN_PROC_BROWSER_TEST_F(WebrtcLoggingPrivateApiTest,
                       CannotResolveIncognitoTabWithoutIncognitoAccess) {
  content::WebContents* incognito_contents =
      PlatformOpenURLOffTheRecord(profile(), GURL("chrome://version"));
  ASSERT_TRUE(incognito_contents);

  base::ListValue parameters;
  base::DictValue request_info;
  request_info.Set("tabId",
                   extensions::ExtensionTabUtil::GetTabId(incognito_contents));
  parameters.Append(std::move(request_info));
  parameters.Append(
      url::Origin::Create(incognito_contents->GetLastCommittedURL())
          .GetURL()
          .spec());
  parameters.Append(true);
  parameters.Append(true);

  // RunFunctionAndExpectError() uses GetProfile() which returns the
  // on-the-record profile. So the incognito tab must not be found.
  RunFunctionAndExpectError<WebrtcLoggingPrivateStartRtpDumpFunction>(
      parameters, extensions::kTabNotFoundError);
}

IN_PROC_BROWSER_TEST_F(WebrtcLoggingPrivateApiTest, TestStartStopRtpDump) {
  // TODO(tommi): As is, these tests are missing verification of the actual
  // RTP dump data.  We should fix that, e.g. use SetDumpWriterForTesting.
  ASSERT_TRUE(StartRtpDump(true, true));
  ASSERT_TRUE(StopRtpDump(true, true));
}

IN_PROC_BROWSER_TEST_F(WebrtcLoggingPrivateApiTest,
                       TestStartStopAudioDebugRecordings) {
  // TODO(guidou): These tests are missing verification of the actual AEC dump
  // data. This will be fixed with a separate browser test.
  // See crbug.com/41228932.
  base::CommandLine::ForCurrentProcess()->AppendSwitch(
      switches::kEnableAudioDebugRecordingsFromExtension);
  ASSERT_TRUE(StartAudioDebugRecordings(0));
  ASSERT_TRUE(StopAudioDebugRecordings());
}

IN_PROC_BROWSER_TEST_F(WebrtcLoggingPrivateApiTest,
                       TestStartTimedAudioDebugRecordings) {
  base::CommandLine::ForCurrentProcess()->AppendSwitch(
      switches::kEnableAudioDebugRecordingsFromExtension);
  ASSERT_TRUE(StartAudioDebugRecordings(1));
}
