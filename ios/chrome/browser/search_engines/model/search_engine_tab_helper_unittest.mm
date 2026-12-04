// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/search_engines/model/search_engine_tab_helper.h"

#import <algorithm>

#import "base/functional/bind.h"
#import "base/functional/callback_helpers.h"
#import "base/strings/utf_string_conversions.h"
#import "base/test/ios/wait_util.h"
#import "components/favicon/core/favicon_service.h"
#import "components/favicon/ios/web_favicon_driver.h"
#import "components/keyed_service/core/service_access_type.h"
#import "components/search_engines/search_engines_test_environment.h"
#import "components/search_engines/template_url_service.h"
#import "ios/chrome/browser/favicon/model/favicon_service_factory.h"
#import "ios/chrome/browser/search_engines/model/template_url_service_factory.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/web/model/chrome_web_client.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/public/navigation/navigation_manager.h"
#import "ios/web/public/test/fakes/fake_navigation_context.h"
#import "ios/web/public/test/fakes/fake_navigation_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/scoped_testing_web_client.h"
#import "ios/web/public/test/web_state_test_util.h"
#import "ios/web/public/test/web_task_environment.h"
#import "ios/web/public/test/web_view_interaction_test_util.h"
#import "net/test/embedded_test_server/embedded_test_server.h"
#import "net/test/embedded_test_server/http_request.h"
#import "net/test/embedded_test_server/http_response.h"
#import "services/data_decoder/public/cpp/test_support/in_process_data_decoder.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "ui/base/page_transition_types.h"

using base::test::ios::kWaitForJSCompletionTimeout;
using base::test::ios::WaitUntilConditionOrTimeout;
using web::test::SubmitWebViewFormWithId;

namespace {
const char kOpenSearchXmlFilePath[] =
    "/ios/testing/data/http_server_files/opensearch.xml";
const char kPonyHtmlFilePath[] =
    "/ios/testing/data/http_server_files/pony.html";
}  // namespace

// Test fixture for SearchEngineTabHelper class.
class SearchEngineTabHelperTest : public PlatformTest {
 public:
  SearchEngineTabHelperTest(const SearchEngineTabHelperTest&) = delete;
  SearchEngineTabHelperTest& operator=(const SearchEngineTabHelperTest&) =
      delete;

 protected:
  SearchEngineTabHelperTest()
      : web_client_(std::make_unique<ChromeWebClient>()) {}

  void SetUp() override {
    PlatformTest::SetUp();

    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        ios::TemplateURLServiceFactory::GetInstance(),
        base::ReturnValueOnce(
            search_engines_test_environment_.ReleaseTemplateURLService()));

    profile_ = std::move(builder).Build();
    web::WebState::CreateParams params(profile_.get());
    web_state_ = web::WebState::Create(params);
    web_state_->GetView();
    web_state_->SetKeepRenderProcessAlive(true);

    favicon::WebFaviconDriver::CreateForWebState(
        web_state(), ios::FaviconServiceFactory::GetForProfile(
                         profile_.get(), ServiceAccessType::IMPLICIT_ACCESS));
    SearchEngineTabHelper::CreateForWebState(web_state());
    server_.ServeFilesFromSourceDirectory(".");
    ASSERT_TRUE(server_.Start());
    template_url_service()->Load();
  }

  // Returns the testing TemplateURLService.
  TemplateURLService* template_url_service() {
    return ios::TemplateURLServiceFactory::GetForProfile(profile_.get());
  }

  web::WebState* web_state() { return web_state_.get(); }

  // Sets up `fake_web_state` with a committed navigation item and a
  // `SearchEngineTabHelper`, and waits for the `TemplateURLService` to load.
  void SetUpFakeWebState(web::FakeWebState* fake_web_state) {
    fake_web_state->SetBrowserState(profile_.get());
    auto navigation_manager = std::make_unique<web::FakeNavigationManager>();
    navigation_manager->AddItem(GURL("https://chromium.test"),
                                ui::PAGE_TRANSITION_TYPED);
    navigation_manager->AddItem(server_.GetURL(kPonyHtmlFilePath),
                                ui::PAGE_TRANSITION_LINK);
    fake_web_state->SetNavigationManager(std::move(navigation_manager));
    favicon::WebFaviconDriver::CreateForWebState(
        fake_web_state,
        ios::FaviconServiceFactory::GetForProfile(
            profile_.get(), ServiceAccessType::IMPLICIT_ACCESS));
    SearchEngineTabHelper::CreateForWebState(fake_web_state);

    ASSERT_GT(
        fake_web_state->GetNavigationManager()->GetLastCommittedItemIndex(), 0);
    ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
      base::RunLoop().RunUntilIdle();
      return template_url_service()->loaded();
    }));
  }

  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  web::WebTaskEnvironment task_environment_{
      web::WebTaskEnvironment::MainThreadType::IO};
  search_engines::SearchEnginesTestEnvironment search_engines_test_environment_;
  web::ScopedTestingWebClient web_client_;
  data_decoder::test::InProcessDataDecoder in_process_data_decoder_;
  std::unique_ptr<TestProfileIOS> profile_;
  std::unique_ptr<web::WebState> web_state_;

  net::EmbeddedTestServer server_;
};

// Tests that SearchEngineTabHelper can add TemplateURL to TemplateURLService
// when a OSDD <link> is found in web page.
TEST_F(SearchEngineTabHelperTest, AddTemplateURLByOpenSearch) {
  GURL page_url("https://chromium.test");
  GURL osdd_url = server_.GetURL(kOpenSearchXmlFilePath);

  // Record the original TemplateURLs in TemplateURLService.
  std::vector<raw_ptr<TemplateURL, DanglingUntriaged>> old_urls =
      template_url_service()->GetTemplateURLs();

  // Load an empty page, and send a message of openSearchUrl from Js.
  web::test::LoadHtml(@"<html></html>", page_url, web_state());
  SearchEngineTabHelper::FromWebState(web_state())
      ->AddTemplateURLByOSDD(page_url, osdd_url);

  // Wait for TemplateURL added to TemplateURLService.
  ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
    base::RunLoop().RunUntilIdle();
    return template_url_service()->GetTemplateURLs().size() ==
           old_urls.size() + 1;
  }));

  // TemplateURLService doesn't guarantee that newly added TemplateURL is
  // appended, so we should check in a general way that only one TemplateURL is
  // added and others remain untouched.
  TemplateURL* new_url = nullptr;
  for (TemplateURL* url : template_url_service()->GetTemplateURLs()) {
    if (!std::ranges::contains(old_urls, url)) {
      ASSERT_FALSE(new_url);
      new_url = url;
    }
  }
  ASSERT_TRUE(new_url);
  EXPECT_EQ(u"chromium.test", new_url->data().keyword());
  EXPECT_EQ(u"Chrooome", new_url->data().short_name());
  EXPECT_EQ(
      "https://chromium.test/index.php?title=chrooome&search={searchTerms}",
      new_url->data().url());
  EXPECT_EQ(GURL("https://chromium.test/favicon.ico"),
            new_url->data().favicon_url);
}

// Tests that SearchEngineTabHelper can add TemplateURL to TemplateURLService
// when a <form> submission generates a searchable URL and leads to a successful
// navigation.
TEST_F(SearchEngineTabHelperTest, AddTemplateURLBySearchableURL) {
  GURL page_url("https://chromium.test");
  // The searchable URL has the origin and the path of the <form> action.
  GURL searchable_url(server_.GetURL(kPonyHtmlFilePath).spec() +
                      "?title=chrooome&search={searchTerms}");
  // HTML of the search engine page, with a <form> navigates to pony.html as
  // search result page.
  NSString* html = [NSString
      stringWithFormat:@"<html><form id='f' action='%s'></form></html>",
                       server_.GetURL(kPonyHtmlFilePath).spec().c_str()];

  // Record the original TemplateURLs in TemplateURLService.
  std::vector<raw_ptr<TemplateURL, DanglingUntriaged>> old_urls =
      template_url_service()->GetTemplateURLs();

  // Load an empty page, and send a message of openSearchUrl from Js.
  web::test::LoadHtml(html, page_url, web_state());
  SearchEngineTabHelper::FromWebState(web_state())
      ->SetSearchableUrl(searchable_url);
  SubmitWebViewFormWithId(web_state(), "f");

  // Wait for TemplateURL added to TemplateURLService.
  ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
    base::RunLoop().RunUntilIdle();
    return template_url_service()->GetTemplateURLs().size() ==
           old_urls.size() + 1;
  }));

  // TemplateURLService doesn't guarantee that newly added TemplateURL is
  // appended, so we should check in a general way that only one TemplateURL is
  // added and others remain untouched.
  TemplateURL* new_url = nullptr;
  for (TemplateURL* url : template_url_service()->GetTemplateURLs()) {
    if (!std::ranges::contains(old_urls, url)) {
      ASSERT_FALSE(new_url);
      new_url = url;
    }
  }
  ASSERT_TRUE(new_url);
  EXPECT_EQ(u"chromium.test", new_url->data().keyword());
  EXPECT_EQ(u"chromium.test", new_url->data().short_name());
  EXPECT_EQ(searchable_url.spec(), new_url->data().url());
  const GURL expected_favicon_url = GURL(page_url.spec() + "favicon.ico");
  EXPECT_EQ(expected_favicon_url, new_url->data().favicon_url);
}

// Test fixture for SearchEngineTabHelper class in incognito mode.
class SearchEngineTabHelperIncognitoTest : public SearchEngineTabHelperTest {
 public:
  SearchEngineTabHelperIncognitoTest(
      const SearchEngineTabHelperIncognitoTest&) = delete;
  SearchEngineTabHelperIncognitoTest& operator=(
      const SearchEngineTabHelperIncognitoTest&) = delete;

 protected:
  SearchEngineTabHelperIncognitoTest() {}

  void SetUp() override {
    SearchEngineTabHelperTest::SetUp();

    ProfileIOS* incognito_profile = profile_->GetOffTheRecordProfile();

    // TemplateURLServiceFactory redirects to the original profile, so it
    // doesn't really matter which profile is used in tests to interact
    // with TemplateURLService.
    ASSERT_EQ(template_url_service(),
              ios::TemplateURLServiceFactory::GetForProfile(incognito_profile));

    web::WebState::CreateParams params(incognito_profile);
    incognito_web_state_ = web::WebState::Create(params);
    incognito_web_state_->SetKeepRenderProcessAlive(true);

    // SearchEngineTabHelper depends on WebFaviconDriver, which must be created
    // before and using the original (non-incognito) profile, in
    // consistency with the logic in AttachTabHelpers().
    favicon::WebFaviconDriver::CreateForWebState(
        incognito_web_state(),
        ios::FaviconServiceFactory::GetForProfile(
            profile_.get(), ServiceAccessType::IMPLICIT_ACCESS));
    SearchEngineTabHelper::CreateForWebState(incognito_web_state());
  }

  web::WebState* incognito_web_state() { return incognito_web_state_.get(); }

 private:
  std::unique_ptr<web::WebState> incognito_web_state_;
};

// Tests that SearchEngineTabHelper doesn't add TemplateURL to
// TemplateURLService when a OSDD <link> is found in web page under incognito
// mode.
TEST_F(SearchEngineTabHelperIncognitoTest,
       NotAddTemplateURLByOpenSearchUnderIncognito) {
  GURL page_url("https://chromium.test");
  GURL osdd_url = server_.GetURL(kOpenSearchXmlFilePath);

  // Record the original TemplateURLs in TemplateURLService.
  std::vector<raw_ptr<TemplateURL, DanglingUntriaged>> old_urls =
      template_url_service()->GetTemplateURLs();

  // Load an empty page, and send a message of openSearchUrl from Js.
  web::test::LoadHtml(@"<html></html>", page_url, incognito_web_state());
  SearchEngineTabHelper::FromWebState(incognito_web_state())
      ->AddTemplateURLByOSDD(page_url, osdd_url);

  // No new TemplateURL should be added to TemplateURLService, wait for timeout.
  ASSERT_FALSE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
    base::RunLoop().RunUntilIdle();
    return template_url_service()->GetTemplateURLs().size() ==
           old_urls.size() + 1;
  }));
  EXPECT_EQ(old_urls, template_url_service()->GetTemplateURLs());
}

// Tests that SearchEngineTabHelper doesn't add TemplateURL to
// TemplateURLService when a <form> submission generates a searchable URL and
// leads to a successful navigation under incognito mode.
TEST_F(SearchEngineTabHelperIncognitoTest,
       NotAddTemplateURLBySearchableURLUnderIncognito) {
  GURL page_url("https://chromium.test");
  // The searchable URL has the origin and the path of the <form> action.
  GURL searchable_url(server_.GetURL(kPonyHtmlFilePath).spec() +
                      "?title=chrooome&search={searchTerms}");
  // HTML of the search engine page, with a <form> navigates to pony.html as
  // search result page.
  NSString* html = [NSString
      stringWithFormat:@"<html><form id='f' action='%s'></form></html>",
                       server_.GetURL(kPonyHtmlFilePath).spec().c_str()];

  // Record the original TemplateURLs in TemplateURLService.
  std::vector<raw_ptr<TemplateURL, DanglingUntriaged>> old_urls =
      template_url_service()->GetTemplateURLs();

  // Load an empty page, and send a message of openSearchUrl from Js.
  web::test::LoadHtml(html, page_url, incognito_web_state());
  SearchEngineTabHelper::FromWebState(incognito_web_state())
      ->SetSearchableUrl(searchable_url);
  SubmitWebViewFormWithId(incognito_web_state(), "f");

  // Wait for TemplateURL added to TemplateURLService.
  ASSERT_FALSE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
    base::RunLoop().RunUntilIdle();
    return template_url_service()->GetTemplateURLs().size() ==
           old_urls.size() + 1;
  }));
  EXPECT_EQ(old_urls, template_url_service()->GetTemplateURLs());
}

// Tests that SearchEngineTabHelper does not crash when AddTemplateURLByOSDD is
// called without a valid navigation item.
TEST_F(SearchEngineTabHelperTest, AddTemplateURLByOSDDWithNullNavigationItem) {
  GURL osdd_url = server_.GetURL(kOpenSearchXmlFilePath);
  SearchEngineTabHelper::FromWebState(web_state())
      ->AddTemplateURLByOSDD(GURL(), osdd_url);
}

// Tests that `SearchEngineTabHelper` does not add a `TemplateURL` when a
// navigation finishes without committing, and clears the stored searchable URL.
TEST_F(SearchEngineTabHelperTest,
       NotAddTemplateURLBySearchableURLOnUncommittedNavigation) {
  GURL searchable_url(
      "https://chromium.test/index.php?title=chrooome&search={searchTerms}");

  // Record the original `TemplateURL`s in `TemplateURLService`.
  std::vector<raw_ptr<TemplateURL, DanglingUntriaged>> old_urls =
      template_url_service()->GetTemplateURLs();

  web::FakeWebState fake_web_state;
  ASSERT_NO_FATAL_FAILURE(SetUpFakeWebState(&fake_web_state));

  SearchEngineTabHelper* tab_helper =
      SearchEngineTabHelper::FromWebState(&fake_web_state);
  tab_helper->SetSearchableUrl(searchable_url);

  GURL form_navigation_url(
      "https://chromium.test/index.php?title=chrooome&search=query");
  web::FakeNavigationContext uncommitted_context;
  uncommitted_context.SetUrl(form_navigation_url);
  uncommitted_context.SetPageTransition(ui::PAGE_TRANSITION_FORM_SUBMIT);
  uncommitted_context.SetHasCommitted(false);
  uncommitted_context.SetIsSameDocument(false);
  uncommitted_context.SetError(nil);
  fake_web_state.OnNavigationStarted(&uncommitted_context);
  fake_web_state.OnNavigationFinished(&uncommitted_context);

  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(old_urls, template_url_service()->GetTemplateURLs());

  // Verify `searchable_url_` was cleared even though the navigation did not
  // commit.
  web::FakeNavigationContext committed_context;
  committed_context.SetUrl(form_navigation_url);
  committed_context.SetPageTransition(ui::PAGE_TRANSITION_FORM_SUBMIT);
  committed_context.SetHasCommitted(true);
  committed_context.SetIsSameDocument(false);
  committed_context.SetError(nil);
  fake_web_state.OnNavigationStarted(&committed_context);
  fake_web_state.OnNavigationFinished(&committed_context);

  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(old_urls, template_url_service()->GetTemplateURLs());

  // Positive control: when `searchable_url` is set and a committed,
  // non-same-document, error-free navigation finishes, a `TemplateURL` is
  // added.
  tab_helper->SetSearchableUrl(searchable_url);
  fake_web_state.OnNavigationStarted(&committed_context);
  fake_web_state.OnNavigationFinished(&committed_context);

  base::RunLoop().RunUntilIdle();
  EXPECT_GT(template_url_service()->GetTemplateURLs().size(), old_urls.size());
}

// Tests that `SearchEngineTabHelper` only adds a `TemplateURL` when the
// navigation that finishes is the submission of the <form> the searchable URL
// was generated from.
TEST_F(SearchEngineTabHelperTest,
       NotAddTemplateURLBySearchableURLOnOtherNavigation) {
  GURL searchable_url(
      "https://chromium.test/index.php?title=chrooome&search={searchTerms}");
  GURL form_navigation_url(
      "https://chromium.test/index.php?title=chrooome&search=query");

  // Record the original number of `TemplateURL`s in `TemplateURLService`.
  // `TemplateURL`s are added synchronously when a navigation finishes.
  const size_t old_urls_count =
      template_url_service()->GetTemplateURLs().size();

  web::FakeWebState fake_web_state;
  ASSERT_NO_FATAL_FAILURE(SetUpFakeWebState(&fake_web_state));

  SearchEngineTabHelper* tab_helper =
      SearchEngineTabHelper::FromWebState(&fake_web_state);

  struct TestCase {
    const char* description;
    GURL navigation_url;
    ui::PageTransition page_transition;
    bool is_post;
  };
  const TestCase test_cases[] = {
      {"Not a form submission", form_navigation_url, ui::PAGE_TRANSITION_LINK,
       false},
      {"Form submission with the POST method", form_navigation_url,
       ui::PAGE_TRANSITION_FORM_SUBMIT, true},
      {"Form submission to another path",
       GURL("https://chromium.test/other.php?search=query"),
       ui::PAGE_TRANSITION_FORM_SUBMIT, false},
      {"Form submission to another origin",
       GURL("https://other.test/index.php?search=query"),
       ui::PAGE_TRANSITION_FORM_SUBMIT, false},
      {"Session history navigation to a form submission", form_navigation_url,
       ui::PageTransitionFromInt(ui::PAGE_TRANSITION_FORM_SUBMIT |
                                 ui::PAGE_TRANSITION_FORWARD_BACK),
       false},
  };
  for (const TestCase& test_case : test_cases) {
    SCOPED_TRACE(test_case.description);
    tab_helper->SetSearchableUrl(searchable_url);

    web::FakeNavigationContext context;
    context.SetUrl(test_case.navigation_url);
    context.SetPageTransition(test_case.page_transition);
    context.SetIsPost(test_case.is_post);
    context.SetHasCommitted(true);
    fake_web_state.OnNavigationStarted(&context);
    fake_web_state.OnNavigationFinished(&context);

    EXPECT_EQ(old_urls_count, template_url_service()->GetTemplateURLs().size());
  }

  // The searchable URL is not used when another navigation finishes after the
  // start of the <form> submission.
  tab_helper->SetSearchableUrl(searchable_url);
  web::FakeNavigationContext form_context;
  form_context.SetUrl(form_navigation_url);
  form_context.SetPageTransition(ui::PAGE_TRANSITION_FORM_SUBMIT);
  form_context.SetHasCommitted(true);
  fake_web_state.OnNavigationStarted(&form_context);
  web::FakeNavigationContext other_context;
  other_context.SetUrl(form_navigation_url);
  other_context.SetHasCommitted(true);
  fake_web_state.OnNavigationFinished(&other_context);

  EXPECT_EQ(old_urls_count, template_url_service()->GetTemplateURLs().size());

  // Positive control: the searchable URL is used when the <form> submission
  // finishes, even if it was reported after the start of the navigation and
  // the navigation was redirected.
  web::FakeNavigationContext redirected_context;
  redirected_context.SetUrl(form_navigation_url);
  redirected_context.SetPageTransition(ui::PAGE_TRANSITION_FORM_SUBMIT);
  redirected_context.SetHasCommitted(true);
  fake_web_state.OnNavigationStarted(&redirected_context);
  tab_helper->SetSearchableUrl(searchable_url);
  redirected_context.SetUrl(GURL("https://other.test/results?search=query"));
  fake_web_state.OnNavigationFinished(&redirected_context);

  EXPECT_EQ(old_urls_count + 1,
            template_url_service()->GetTemplateURLs().size());
}

// Tests that `SearchEngineTabHelper` keeps the searchable URL when a
// same-document navigation or a navigation that does not commit finishes while
// the submission of the <form> is in progress.
TEST_F(SearchEngineTabHelperTest,
       AddTemplateURLBySearchableURLAfterUnrelatedNavigations) {
  GURL searchable_url(
      "https://chromium.test/index.php?title=chrooome&search={searchTerms}");
  GURL form_navigation_url(
      "https://chromium.test/index.php?title=chrooome&search=query");

  const size_t old_urls_count =
      template_url_service()->GetTemplateURLs().size();

  web::FakeWebState fake_web_state;
  ASSERT_NO_FATAL_FAILURE(SetUpFakeWebState(&fake_web_state));
  SearchEngineTabHelper* tab_helper =
      SearchEngineTabHelper::FromWebState(&fake_web_state);

  tab_helper->SetSearchableUrl(searchable_url);
  web::FakeNavigationContext form_context;
  form_context.SetUrl(form_navigation_url);
  form_context.SetPageTransition(ui::PAGE_TRANSITION_FORM_SUBMIT);
  form_context.SetHasCommitted(true);
  fake_web_state.OnNavigationStarted(&form_context);

  web::FakeNavigationContext same_document_context;
  same_document_context.SetUrl(GURL("https://chromium.test/#fragment"));
  same_document_context.SetHasCommitted(true);
  same_document_context.SetIsSameDocument(true);
  fake_web_state.OnNavigationStarted(&same_document_context);
  fake_web_state.OnNavigationFinished(&same_document_context);

  web::FakeNavigationContext uncommitted_context;
  uncommitted_context.SetUrl(GURL("https://chromium.test/other"));
  uncommitted_context.SetHasCommitted(false);
  fake_web_state.OnNavigationFinished(&uncommitted_context);

  EXPECT_EQ(old_urls_count, template_url_service()->GetTemplateURLs().size());

  fake_web_state.OnNavigationFinished(&form_context);

  EXPECT_EQ(old_urls_count + 1,
            template_url_service()->GetTemplateURLs().size());
}
