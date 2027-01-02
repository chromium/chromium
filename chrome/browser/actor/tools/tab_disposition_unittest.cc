// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/tools/tab_disposition.h"

#include <memory>
#include <optional>
#include <string>

#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/types/optional_ref.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/testing_profile.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_data.h"
#include "components/search_engines/template_url_service.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace actor {
namespace {

class TabDispositionTest : public testing::Test {
 protected:
  void SetUp() override {
    profile_ = TestingProfile::Builder().Build();
    TemplateURLServiceFactory::GetInstance()->SetTestingFactoryAndUse(
        profile_.get(),
        base::BindRepeating(&TemplateURLServiceFactory::BuildInstanceFor));
    template_url_service_ =
        TemplateURLServiceFactory::GetForProfile(profile_.get());
    ASSERT_TRUE(template_url_service_);
    template_url_service_->Load();
    ASSERT_TRUE(template_url_service_->loaded());
  }

  void TearDown() override { template_url_service_ = nullptr; }

  void SetDefaultSearchProviderUrl(const std::string& search_url) {
    TemplateURLData data;
    data.SetURL(search_url);
    data.SetShortName(u"DefaultSearch");
    data.SetKeyword(u"default");
    TemplateURL* default_url =
        template_url_service_->Add(std::make_unique<TemplateURL>(data));
    ASSERT_TRUE(default_url);
    template_url_service_->SetUserSelectedDefaultSearchProvider(default_url);
  }

  content::BrowserTaskEnvironment task_environment_;
  std::unique_ptr<TestingProfile> profile_;
  raw_ptr<TemplateURLService> template_url_service_ = nullptr;
};

TEST_F(TabDispositionTest, ResolveExplicitTabDisposition) {
  EXPECT_EQ(ResolveExplicitTabDisposition(TabDisposition::kExistingTab),
            ResolvedTabDisposition::kExistingTab);
  EXPECT_EQ(ResolveExplicitTabDisposition(TabDisposition::kNewForegroundTab),
            ResolvedTabDisposition::kNewForegroundTab);
  EXPECT_EQ(ResolveExplicitTabDisposition(TabDisposition::kNewBackgroundTab),
            ResolvedTabDisposition::kNewBackgroundTab);
}

TEST_F(TabDispositionTest, ResolveTabDispositionExplicitOverrides) {
  EXPECT_EQ(ResolveTabDisposition(TabDisposition::kExistingTab, *profile_,
                                  GURL("https://allrecipes.com/recipe"),
                                  GURL("https://www.cnn.com/")),
            ResolvedTabDisposition::kExistingTab);
  EXPECT_EQ(ResolveTabDisposition(TabDisposition::kNewForegroundTab, *profile_,
                                  GURL("https://www.wikipedia.org/"),
                                  GURL("https://wikipedia.org/wiki/A")),
            ResolvedTabDisposition::kNewForegroundTab);
  EXPECT_EQ(ResolveTabDisposition(TabDisposition::kNewBackgroundTab, *profile_,
                                  GURL("about:blank")),
            ResolvedTabDisposition::kNewBackgroundTab);
}

TEST_F(TabDispositionTest, ResolveTabDispositionDefaultBlankAndNtp) {
  const GURL other_url("https://other.example/");
  EXPECT_EQ(ResolveTabDisposition(TabDisposition::kDefault, *profile_, GURL(),
                                  other_url),
            ResolvedTabDisposition::kExistingTab);
  EXPECT_EQ(ResolveTabDisposition(TabDisposition::kDefault, *profile_,
                                  GURL("not a url"), other_url),
            ResolvedTabDisposition::kExistingTab);
  EXPECT_EQ(ResolveTabDisposition(TabDisposition::kDefault, *profile_,
                                  GURL("about:blank"), other_url),
            ResolvedTabDisposition::kExistingTab);
  EXPECT_EQ(
      ResolveTabDisposition(TabDisposition::kDefault, *profile_,
                            GURL(chrome::kChromeUINewTabURL), other_url),
      ResolvedTabDisposition::kExistingTab);
#if BUILDFLAG(IS_ANDROID)
  EXPECT_EQ(
      ResolveTabDisposition(TabDisposition::kDefault, *profile_,
                            GURL(chrome::kChromeUINativeNewTabURL), other_url),
      ResolvedTabDisposition::kExistingTab);
#else
  EXPECT_EQ(
      ResolveTabDisposition(TabDisposition::kDefault, *profile_,
                            GURL(chrome::kChromeUINewTabPageURL), other_url),
      ResolvedTabDisposition::kExistingTab);
#endif
  EXPECT_EQ(
      ResolveTabDisposition(TabDisposition::kDefault, *profile_,
                            GURL("https://example.com/article"), other_url),
      ResolvedTabDisposition::kNewForegroundTab);
}

TEST_F(TabDispositionTest, ResolveTabDispositionDefaultSameHostAndCrossSite) {
  EXPECT_EQ(
      ResolveTabDisposition(TabDisposition::kDefault, *profile_,
                            GURL("about:blank"), GURL("https://cnn.com/")),
      ResolvedTabDisposition::kExistingTab);
  EXPECT_EQ(ResolveTabDisposition(TabDisposition::kDefault, *profile_,
                                  GURL(chrome::kChromeUINewTabURL),
                                  GURL("https://cnn.com/")),
            ResolvedTabDisposition::kExistingTab);
  EXPECT_EQ(
      ResolveTabDisposition(TabDisposition::kDefault, *profile_,
                            GURL("https://en.wikipedia.org/wiki/Bread"),
                            GURL("https://en.wikipedia.org/wiki/Sourdough")),
      ResolvedTabDisposition::kExistingTab);
  EXPECT_EQ(ResolveTabDisposition(TabDisposition::kDefault, *profile_,
                                  GURL("https://www.wikipedia.org/"),
                                  GURL("https://wikipedia.org/wiki/A")),
            ResolvedTabDisposition::kExistingTab);
  EXPECT_EQ(ResolveTabDisposition(TabDisposition::kDefault, *profile_,
                                  GURL("https://m.amazon.com/gp/cart"),
                                  GURL("https://www.amazon.com/")),
            ResolvedTabDisposition::kExistingTab);

  EXPECT_EQ(ResolveTabDisposition(TabDisposition::kDefault, *profile_,
                                  GURL("https://allrecipes.com/recipe"),
                                  GURL("https://www.cnn.com/")),
            ResolvedTabDisposition::kNewForegroundTab);
  EXPECT_EQ(ResolveTabDisposition(TabDisposition::kDefault, *profile_,
                                  GURL("https://docs.google.com/document/d/1"),
                                  GURL("https://mail.google.com/mail/u/0/")),
            ResolvedTabDisposition::kNewForegroundTab);
  EXPECT_EQ(ResolveTabDisposition(TabDisposition::kDefault, *profile_,
                                  GURL("https://sports.yahoo.com/"),
                                  GURL("https://mail.yahoo.com/")),
            ResolvedTabDisposition::kNewForegroundTab);
  EXPECT_EQ(ResolveTabDisposition(TabDisposition::kDefault, *profile_,
                                  GURL("https://foo.github.io/docs"),
                                  GURL("https://bar.github.io/")),
            ResolvedTabDisposition::kNewForegroundTab);
  EXPECT_EQ(ResolveTabDisposition(TabDisposition::kDefault, *profile_,
                                  GURL("https://127.0.0.1:8080/a"),
                                  GURL("https://127.0.0.2:8080/")),
            ResolvedTabDisposition::kNewForegroundTab);
  EXPECT_EQ(ResolveTabDisposition(TabDisposition::kDefault, *profile_,
                                  GURL("chrome://settings/"),
                                  GURL("https://settings/")),
            ResolvedTabDisposition::kNewForegroundTab);
  EXPECT_EQ(ResolveTabDisposition(TabDisposition::kDefault, *profile_,
                                  GURL("chrome://history/"),
                                  GURL("https://history/")),
            ResolvedTabDisposition::kNewForegroundTab);
  EXPECT_EQ(ResolveTabDisposition(TabDisposition::kDefault, *profile_,
                                  GURL("file://example.com/a"),
                                  GURL("https://example.com/")),
            ResolvedTabDisposition::kNewForegroundTab);
}

TEST_F(TabDispositionTest, ResolveTabDisposition_GoogleDse) {
  SetDefaultSearchProviderUrl("https://www.google.com/search?q={searchTerms}");
  const GURL dse_serp("https://www.google.com/search?q=cats");

  for (const base::optional_ref<const GURL>& target :
       {base::optional_ref<const GURL>(),
        base::optional_ref<const GURL>(dse_serp)}) {
    EXPECT_EQ(ResolveTabDisposition(TabDisposition::kDefault, *profile_, GURL(),
                                    target),
              ResolvedTabDisposition::kExistingTab);
    EXPECT_EQ(ResolveTabDisposition(TabDisposition::kDefault, *profile_,
                                    GURL("about:blank"), target),
              ResolvedTabDisposition::kExistingTab);
    EXPECT_EQ(ResolveTabDisposition(TabDisposition::kDefault, *profile_,
                                    GURL(chrome::kChromeUINewTabURL), target),
              ResolvedTabDisposition::kExistingTab);
    EXPECT_EQ(ResolveTabDisposition(TabDisposition::kDefault, *profile_,
                                    GURL("https://www.google.com/"), target),
              ResolvedTabDisposition::kExistingTab);
    EXPECT_EQ(
        ResolveTabDisposition(TabDisposition::kDefault, *profile_,
                              GURL("https://www.google.com/webhp"), target),
        ResolvedTabDisposition::kExistingTab);
    EXPECT_EQ(ResolveTabDisposition(
                  TabDisposition::kDefault, *profile_,
                  GURL("https://www.google.com/search?q=frogs"), target),
              ResolvedTabDisposition::kExistingTab);

    // Non-search pages on google.com and arbitrary content sites must not be
    // clobbered by a new DSE search.
    EXPECT_EQ(
        ResolveTabDisposition(TabDisposition::kDefault, *profile_,
                              GURL("https://www.google.com/chrome/"), target),
        ResolvedTabDisposition::kNewForegroundTab);
    EXPECT_EQ(
        ResolveTabDisposition(TabDisposition::kDefault, *profile_,
                              GURL("https://www.google.com/finance/"), target),
        ResolvedTabDisposition::kNewForegroundTab);
    EXPECT_EQ(
        ResolveTabDisposition(TabDisposition::kDefault, *profile_,
                              GURL("https://example.com/recipe.html"), target),
        ResolvedTabDisposition::kNewForegroundTab);
  }
}

TEST_F(TabDispositionTest, ResolveTabDisposition_CustomDse) {
  SetDefaultSearchProviderUrl("https://www.bing.com/search?q={searchTerms}");
  const GURL dse_serp("https://www.bing.com/search?q=dogs");

  for (const base::optional_ref<const GURL>& target :
       {base::optional_ref<const GURL>(),
        base::optional_ref<const GURL>(dse_serp)}) {
    EXPECT_EQ(ResolveTabDisposition(TabDisposition::kDefault, *profile_,
                                    GURL("https://bing.com/"), target),
              ResolvedTabDisposition::kExistingTab);
    EXPECT_EQ(ResolveTabDisposition(TabDisposition::kDefault, *profile_,
                                    GURL("https://www.bing.com/search?q=cats"),
                                    target),
              ResolvedTabDisposition::kExistingTab);
    EXPECT_EQ(ResolveTabDisposition(TabDisposition::kDefault, *profile_,
                                    GURL("https://www.bing.com/maps"), target),
              ResolvedTabDisposition::kNewForegroundTab);
    EXPECT_EQ(
        ResolveTabDisposition(TabDisposition::kDefault, *profile_,
                              GURL("https://example.com/article"), target),
        ResolvedTabDisposition::kNewForegroundTab);
  }
}

TEST_F(TabDispositionTest, ParseTabOpenDispositionParam) {
  EXPECT_EQ(ParseTabOpenDispositionParam(base::DictValue()),
            TabDisposition::kDefault);

  EXPECT_EQ(ParseTabOpenDispositionParam(base::DictValue().Set(
                kTabOpenDispositionParamName, "current_tab")),
            TabDisposition::kExistingTab);
  EXPECT_EQ(ParseTabOpenDispositionParam(
                base::DictValue().Set(kTabOpenDispositionParamName, "new_tab")),
            TabDisposition::kNewForegroundTab);

  EXPECT_EQ(ParseTabOpenDispositionParam(
                base::DictValue().Set(kTabOpenDispositionParamName, "")),
            std::nullopt);
  EXPECT_EQ(ParseTabOpenDispositionParam(
                base::DictValue().Set(kTabOpenDispositionParamName, "invalid")),
            std::nullopt);
  EXPECT_EQ(ParseTabOpenDispositionParam(
                base::DictValue().Set(kTabOpenDispositionParamName, true)),
            std::nullopt);
  EXPECT_EQ(ParseTabOpenDispositionParam(
                base::DictValue().Set(kTabOpenDispositionParamName, 1)),
            std::nullopt);
}

}  // namespace
}  // namespace actor
