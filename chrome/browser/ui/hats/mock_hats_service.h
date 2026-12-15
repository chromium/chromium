// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_HATS_MOCK_HATS_SERVICE_H_
#define CHROME_BROWSER_UI_HATS_MOCK_HATS_SERVICE_H_

#include <memory>

#include "build/build_config.h"
#include "content/public/browser/web_contents.h"
#include "testing/gmock/include/gmock/gmock.h"

#if BUILDFLAG(IS_ANDROID)
#include "chrome/browser/ui/hats/hats_service.h"
#else
#include "chrome/browser/ui/hats/hats_service_desktop.h"
#endif

namespace content {
class BrowserContext;
}

class KeyedService;
class Profile;

class MockHatsService :
#if BUILDFLAG(IS_ANDROID)
    public HatsService
#else
    public HatsServiceDesktop
#endif
{
 public:
  explicit MockHatsService(Profile* profile);
  ~MockHatsService() override;

  MOCK_METHOD(HatsService::LaunchError,
              LaunchSurvey,
              (const std::string& trigger,
               base::OnceClosure success_callback,
               base::OnceClosure failure_callback,
               (const SurveyBitsData&)survey_specific_bits_data,
               (const SurveyStringData&)survey_specific_string_data,
               (const std::optional<std::string>&)supplied_trigger_id,
               (const SurveyOptions&)survey_options),
              (override));
  MOCK_METHOD(HatsService::LaunchError,
              LaunchSurveyForWebContents,
              (const std::string& trigger,
               (content::WebContents*)web_contents,
               (const SurveyBitsData&)survey_specific_bits_data,
               (const SurveyStringData&)survey_specific_string_data,
               base::OnceClosure success_callback,
               base::OnceClosure failure_callback,
               const std::optional<std::string>& supplied_trigger_id,
               const HatsService::SurveyOptions& survey_options),
              (override));
  MOCK_METHOD(HatsService::LaunchError,
              LaunchDelayedSurvey,
              (const std::string& trigger,
               int timeout_ms,
               (const SurveyBitsData&)survey_specific_bits_data,
               (const SurveyStringData&)survey_specific_string_data),
              (override));
  MOCK_METHOD(HatsService::LaunchError,
              LaunchDelayedSurveyForWebContents,
              (const std::string& trigger,
               content::WebContents* web_contents,
               int timeout_ms,
               (const SurveyBitsData&)survey_specific_bits_data,
               (const SurveyStringData&)survey_specific_string_data,
               (HatsService::NavigationBehavior)navigation_behavior,
               base::OnceClosure success_callback,
               base::OnceClosure failure_callback,
               const std::optional<std::string>& supplied_trigger_id,
               const HatsService::SurveyOptions& survey_options),
              (override));
#if !BUILDFLAG(IS_ANDROID)
  MOCK_METHOD(void, HatsNextDialogClosed, (), (override));
#else
  MOCK_METHOD(bool,
              CanShowSurvey,
              (const std::string& trigger),
              (const, override));
  MOCK_METHOD(void, RecordSurveyAsShown, (std::string trigger_id), (override));
#endif
  MOCK_METHOD(bool, CanShowAnySurvey, (bool user_prompted), (const, override));
};

std::unique_ptr<KeyedService> BuildMockHatsService(
    content::BrowserContext* context);

#endif  // CHROME_BROWSER_UI_HATS_MOCK_HATS_SERVICE_H_
