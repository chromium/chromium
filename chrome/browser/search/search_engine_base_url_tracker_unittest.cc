// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/search/search_engine_base_url_tracker.h"

#include <memory>
#include <string_view>

#include "base/strings/strcat.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/mock_callback.h"
#include "chrome/browser/search_engines/template_url_service_factory_test_util.h"
#include "chrome/browser/search_engines/ui_thread_search_terms_data.h"
#include "chrome/test/base/testing_profile.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_service.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gtest/include/gtest/gtest.h"

class SearchEngineBaseURLTrackerTest : public testing::Test {
 protected:
  void SetUp() override {
    util_ = std::make_unique<TemplateURLServiceFactoryTestUtil>(&profile_);
    util_->VerifyLoad();
    SetUserSelectedDefaultSearchProvider("{google:baseURL}");
  }

  void SetUserSelectedDefaultSearchProvider(std::string_view base_url) {
    TemplateURLData data;
    data.SetShortName(base::UTF8ToUTF16(base_url));
    data.SetKeyword(base::UTF8ToUTF16(base_url));
    data.SetURL(base::StrCat({base_url, "url?bar={searchTerms}"}));
    data.new_tab_url = base::StrCat({base_url, "newtab"});
    data.alternate_urls.push_back(
        base::StrCat({base_url, "alt#quux={searchTerms}"}));

    TemplateURLService* service = util_->model();
    TemplateURL* template_url =
        service->Add(std::make_unique<TemplateURL>(data));
    service->SetUserSelectedDefaultSearchProvider(template_url);
  }

  TemplateURLService* template_url_service() { return util_->model(); }

 private:
  content::BrowserTaskEnvironment task_environment_;
  TestingProfile profile_;
  std::unique_ptr<TemplateURLServiceFactoryTestUtil> util_;
};

TEST_F(SearchEngineBaseURLTrackerTest, DispatchDefaultSearchProviderChanged) {
  base::MockCallback<SearchEngineBaseURLTracker::BaseURLChangedCallback>
      callback;
  SearchEngineBaseURLTracker tracker(
      template_url_service(), std::make_unique<UIThreadSearchTermsData>(),
      callback.Get());

  // Changing the search provider should invoke the callback.
  EXPECT_CALL(
      callback,
      Run(SearchEngineBaseURLTracker::ChangeReason::DEFAULT_SEARCH_PROVIDER));
  SetUserSelectedDefaultSearchProvider("https://bar.com/");
}
