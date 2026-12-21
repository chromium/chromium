// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ios/chrome/browser/search_engines/model/template_url_service_client_impl.h"

#include <memory>

#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/run_loop.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "components/history/core/browser/history_service.h"
#include "components/history/core/browser/history_types.h"
#include "components/history/core/test/history_service_test_util.h"
#include "components/search_engines/search_engines_test_environment.h"
#include "components/search_engines/search_terms_data.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_data.h"
#include "components/search_engines/template_url_service.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"

namespace {

constexpr base::Time kOldTime = base::Time::FromSecondsSinceUnixEpoch(1000);
constexpr char16_t kCustomKeyword[] = u"custom";
constexpr char kCustomSearchURL[] =
    "https://custom.example/search?q={searchTerms}";
constexpr char kCustomSearchVisitURL[] = "https://custom.example/search?q=cats";

class TemplateURLServiceClientImplTest : public testing::Test {
 protected:
  void SetUp() override {
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
    history_service_ =
        history::CreateHistoryService(temp_dir_.GetPath(), /*create_db=*/true);
    ASSERT_TRUE(history_service_);

    search_engines::SearchEnginesTestEnvironment::ServiceFactories factories;
    factories.template_url_service_factory = base::BindRepeating(
        [](history::HistoryService* history_service,
           search_engines::SearchEnginesTestEnvironment& environment) {
          return std::make_unique<TemplateURLService>(
              environment.pref_service(),
              environment.search_engine_choice_service(),
              environment.prepopulate_data_resolver(),
              environment.regional_capabilities_service(),
              environment.profile_metrics_service(),
              std::make_unique<SearchTermsData>(),
              /*web_data_service=*/nullptr,
              std::make_unique<ios::TemplateURLServiceClientImpl>(
                  history_service),
              base::RepeatingClosure());
        },
        base::Unretained(history_service_.get()));

    search_engines_test_environment_ =
        std::make_unique<search_engines::SearchEnginesTestEnvironment>(
            search_engines::SearchEnginesTestEnvironment::Deps{}, factories);
    template_url_service()->Load();

    TemplateURLData data;
    data.SetShortName(u"Custom");
    data.SetKeyword(kCustomKeyword);
    data.SetURL(kCustomSearchURL);
    data.last_visited = kOldTime;
    ASSERT_TRUE(
        template_url_service()->Add(std::make_unique<TemplateURL>(data)));
  }

  void TearDown() override {
    search_engines_test_environment_->Shutdown();
    base::RunLoop run_loop;
    history_service_->SetOnBackendDestroyTask(run_loop.QuitClosure());
    history_service_->Shutdown();
    run_loop.Run();
  }

  TemplateURLService* template_url_service() {
    return search_engines_test_environment_->template_url_service();
  }

  const TemplateURL* custom_template_url() {
    return template_url_service()->GetTemplateURLForKeyword(kCustomKeyword);
  }

  void AddHistoryVisit(
      history::VisitSource source,
      history::VisitResponseCodeCategory response_code_category =
          history::VisitResponseCodeCategory::kNot404) {
    history::HistoryAddPageArgs args;
    args.url = GURL(kCustomSearchVisitURL);
    args.time = base::Time::Now();
    args.transition = ui::PAGE_TRANSITION_TYPED;
    // `HistoryBackend::AddPage()` requires 404 visits to be marked hidden.
    args.hidden =
        response_code_category == history::VisitResponseCodeCategory::k404;
    args.visit_source = source;
    args.response_code_category = response_code_category;
    history_service_->AddPage(args);
    history::BlockUntilHistoryProcessesPendingRequests(history_service_.get());
  }

 private:
  base::test::TaskEnvironment task_environment_;
  base::ScopedTempDir temp_dir_;
  std::unique_ptr<history::HistoryService> history_service_;
  std::unique_ptr<search_engines::SearchEnginesTestEnvironment>
      search_engines_test_environment_;
};

// Tests that `SOURCE_ACTOR` visits are ignored and do not update `last_visited`
// on matching `TemplateURL`s.
TEST_F(TemplateURLServiceClientImplTest, IgnoresActorVisits) {
  AddHistoryVisit(history::SOURCE_ACTOR);
  ASSERT_TRUE(custom_template_url());
  EXPECT_EQ(custom_template_url()->last_visited(), kOldTime);
}

// Tests that `SOURCE_BROWSED` visits are forwarded to `TemplateURLService` and
// update `last_visited` on matching `TemplateURL`s.
TEST_F(TemplateURLServiceClientImplTest, ProcessesBrowsedVisits) {
  AddHistoryVisit(history::SOURCE_BROWSED);
  ASSERT_TRUE(custom_template_url());
  EXPECT_NE(custom_template_url()->last_visited(), kOldTime);
}

// Tests that 404 visits are ignored and do not update `last_visited` on
// matching `TemplateURL`s.
TEST_F(TemplateURLServiceClientImplTest, Ignores404Visits) {
  AddHistoryVisit(history::SOURCE_BROWSED,
                  history::VisitResponseCodeCategory::k404);
  ASSERT_TRUE(custom_template_url());
  EXPECT_EQ(custom_template_url()->last_visited(), kOldTime);
}

}  // namespace
