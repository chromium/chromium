// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/password_manager/password_change/cross_origin_navigation_observer.h"

#include <memory>
#include <string>
#include <vector>

#include "base/containers/flat_set.h"
#include "base/functional/callback_helpers.h"
#include "base/test/bind.h"
#include "base/test/mock_callback.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/affiliations/core/browser/affiliation_utils.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace {

constexpr char kChangePwdUrl[] =
    "https://www.foo.com/.well-known/change-password";

}  // namespace

class CrossOriginNavigationObserverTest
    : public ChromeRenderViewHostTestHarness {
 public:
  CrossOriginNavigationObserverTest() = default;
  ~CrossOriginNavigationObserverTest() override = default;

  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    NavigateAndCommit(GURL(kChangePwdUrl));
  }
};

TEST_F(CrossOriginNavigationObserverTest, NoNavigationAfterwards) {
  base::MockOnceClosure on_navigated_to_different_origin;
  EXPECT_CALL(on_navigated_to_different_origin, Run).Times(0);

  CrossOriginNavigationObserver observer(
      web_contents(), web_contents()->GetURL(), /*affiliations=*/{},
      /*psl_extension_list=*/{}, on_navigated_to_different_origin.Get());
}

TEST_F(CrossOriginNavigationObserverTest, NavigationInTheSameDomain) {
  base::MockOnceClosure on_navigated_to_different_origin;
  EXPECT_CALL(on_navigated_to_different_origin, Run).Times(0);

  CrossOriginNavigationObserver observer(
      web_contents(), web_contents()->GetURL(), /*affiliations=*/{},
      /*psl_extension_list=*/{}, on_navigated_to_different_origin.Get());

  NavigateAndCommit(GURL("https://www.foo.com/settings/"));
  NavigateAndCommit(GURL("https://www.foo.com/settings/password"));
}

TEST_F(CrossOriginNavigationObserverTest, NavigationToSubdomain) {
  base::MockOnceClosure on_navigated_to_different_origin;
  EXPECT_CALL(on_navigated_to_different_origin, Run).Times(0);

  CrossOriginNavigationObserver observer(
      web_contents(), web_contents()->GetURL(), /*affiliations=*/{},
      /*psl_extension_list=*/{}, on_navigated_to_different_origin.Get());

  NavigateAndCommit(GURL("https://account.foo.com/settings/"));
  NavigateAndCommit(GURL("https://account.foo.com/settings/password"));
}

TEST_F(CrossOriginNavigationObserverTest, NavigationToDifferentDomain) {
  base::MockOnceClosure on_navigated_to_different_origin;
  EXPECT_CALL(on_navigated_to_different_origin, Run);

  CrossOriginNavigationObserver observer(
      web_contents(), web_contents()->GetURL(), /*affiliations=*/{},
      /*psl_extension_list=*/{}, on_navigated_to_different_origin.Get());

  NavigateAndCommit(GURL("https://www.bar.com/settings/"));
}

TEST_F(CrossOriginNavigationObserverTest,
       NavigationToDifferentSchemeSameDomainTriggersCallback) {
  base::MockOnceClosure on_navigated_to_different_origin;
  EXPECT_CALL(on_navigated_to_different_origin, Run);

  CrossOriginNavigationObserver observer(
      web_contents(), web_contents()->GetURL(), /*affiliations=*/{},
      /*psl_extension_list=*/{}, on_navigated_to_different_origin.Get());

  NavigateAndCommit(GURL("http://www.foo.com/settings/"));
}

TEST_F(CrossOriginNavigationObserverTest,
       NavigationToDifferentPortSameDomainTriggersCallback) {
  base::MockOnceClosure on_navigated_to_different_origin;
  EXPECT_CALL(on_navigated_to_different_origin, Run);

  CrossOriginNavigationObserver observer(
      web_contents(), web_contents()->GetURL(), /*affiliations=*/{},
      /*psl_extension_list=*/{}, on_navigated_to_different_origin.Get());

  NavigateAndCommit(GURL("https://www.foo.com:8443/settings/"));
}

TEST_F(CrossOriginNavigationObserverTest, NavigationToAffiliatedDomain) {
  base::MockOnceClosure on_navigated_to_different_origin;
  EXPECT_CALL(on_navigated_to_different_origin, Run).Times(0);

  std::vector<affiliations::FacetURI> affiliations = {
      affiliations::FacetURI::FromCanonicalSpec("https://www.foo.com"),
      affiliations::FacetURI::FromCanonicalSpec("https://www.bar.com"),
  };

  CrossOriginNavigationObserver observer(
      web_contents(), web_contents()->GetURL(), affiliations,
      /*psl_extension_list=*/{}, on_navigated_to_different_origin.Get());

  NavigateAndCommit(GURL("https://www.bar.com/settings/"));
}

TEST_F(CrossOriginNavigationObserverTest,
       NavigationToAffiliatedSubdomainAllowedWithoutEPSL) {
  base::MockOnceClosure on_navigated_to_different_origin;
  EXPECT_CALL(on_navigated_to_different_origin, Run).Times(0);

  std::vector<affiliations::FacetURI> affiliations = {
      affiliations::FacetURI::FromCanonicalSpec("https://www.bar.com"),
  };

  CrossOriginNavigationObserver observer(
      web_contents(), web_contents()->GetURL(), affiliations,
      /*psl_extension_list=*/{}, on_navigated_to_different_origin.Get());

  NavigateAndCommit(GURL("https://accounts.bar.com/"));
}

TEST_F(CrossOriginNavigationObserverTest,
       IgnoresInvalidOrNotHttpsAffiliatedFacets) {
  base::MockOnceClosure on_navigated_to_different_origin;
  EXPECT_CALL(on_navigated_to_different_origin, Run);

  std::vector<affiliations::FacetURI> affiliations = {
      affiliations::FacetURI::FromCanonicalSpec(
          "android://hash@com.example.app"),
      // The HTTP facet (not HTTPS) will be ignored.
      affiliations::FacetURI::FromPotentiallyInvalidSpec("http://www.bar.com"),
      affiliations::FacetURI(),
  };

  CrossOriginNavigationObserver observer(
      web_contents(), web_contents()->GetURL(), affiliations,
      /*psl_extension_list=*/{}, on_navigated_to_different_origin.Get());

  EXPECT_FALSE(
      observer.IsNavigationAllowed(GURL("https://com.example.app/settings/")));
  NavigateAndCommit(GURL("https://www.bar.com/"));
}

TEST_F(CrossOriginNavigationObserverTest,
       DomainInPSLExtensionListAllowsSameSubdomain) {
  CrossOriginNavigationObserver observer(
      web_contents(), web_contents()->GetURL(), /*affiliations=*/{},
      /*psl_extension_list=*/{"foo.com"}, base::DoNothing());

  EXPECT_TRUE(
      observer.IsNavigationAllowed(GURL("https://www.foo.com/settings/")));
}

TEST_F(CrossOriginNavigationObserverTest,
       DomainInPSLExtensionListRejectsBarePSLDomain) {
  CrossOriginNavigationObserver observer(
      web_contents(), web_contents()->GetURL(), /*affiliations=*/{},
      /*psl_extension_list=*/{"foo.com"}, base::DoNothing());

  EXPECT_FALSE(observer.IsNavigationAllowed(GURL("https://foo.com/")));
}

TEST_F(CrossOriginNavigationObserverTest,
       DomainInPSLExtensionListRejectsSiblingSubdomain) {
  base::MockOnceClosure on_navigated_to_different_origin;
  EXPECT_CALL(on_navigated_to_different_origin, Run);

  CrossOriginNavigationObserver observer(
      web_contents(), web_contents()->GetURL(), /*affiliations=*/{},
      /*psl_extension_list=*/{"foo.com"},
      on_navigated_to_different_origin.Get());

  NavigateAndCommit(GURL("https://other.foo.com/settings/"));
}

TEST_F(CrossOriginNavigationObserverTest,
       AffiliatedFacetInPSLExtensionListAllowsMatchingSubdomain) {
  std::vector<affiliations::FacetURI> affiliations = {
      affiliations::FacetURI::FromCanonicalSpec("https://www.foo.com"),
      affiliations::FacetURI::FromCanonicalSpec("https://sub.bar.com"),
  };

  CrossOriginNavigationObserver observer(
      web_contents(), web_contents()->GetURL(), affiliations,
      /*psl_extension_list=*/{"bar.com"}, base::DoNothing());

  EXPECT_TRUE(
      observer.IsNavigationAllowed(GURL("https://sub.bar.com/settings/")));
}

TEST_F(CrossOriginNavigationObserverTest,
       AffiliatedFacetInPSLExtensionListRejectsSiblingSubdomain) {
  base::MockOnceClosure on_navigated_to_different_origin;
  EXPECT_CALL(on_navigated_to_different_origin, Run);

  std::vector<affiliations::FacetURI> affiliations = {
      affiliations::FacetURI::FromCanonicalSpec("https://www.foo.com"),
      affiliations::FacetURI::FromCanonicalSpec("https://sub.bar.com"),
  };

  CrossOriginNavigationObserver observer(
      web_contents(), web_contents()->GetURL(), affiliations,
      /*psl_extension_list=*/{"bar.com"},
      on_navigated_to_different_origin.Get());

  NavigateAndCommit(GURL("https://other.bar.com/settings/"));
}

TEST_F(CrossOriginNavigationObserverTest,
       MultipleCrossOriginNavigationsOnlyTriggerCallbackOnce) {
  base::MockOnceClosure on_navigated_to_different_origin;
  EXPECT_CALL(on_navigated_to_different_origin, Run).Times(1);

  CrossOriginNavigationObserver observer(
      web_contents(), web_contents()->GetURL(), /*affiliations=*/{},
      /*psl_extension_list=*/{}, on_navigated_to_different_origin.Get());

  NavigateAndCommit(GURL("https://www.bar.com/settings/"));
  NavigateAndCommit(GURL("https://www.baz.com/settings/"));
}

TEST_F(CrossOriginNavigationObserverTest, CallbackMayDestroyObserver) {
  std::unique_ptr<CrossOriginNavigationObserver> observer;
  bool callback_called = false;
  observer = std::make_unique<CrossOriginNavigationObserver>(
      web_contents(), web_contents()->GetURL(),
      std::vector<affiliations::FacetURI>{}, base::flat_set<std::string>{},
      base::BindLambdaForTesting([&]() {
        callback_called = true;
        observer.reset();
      }));

  NavigateAndCommit(GURL("https://www.bar.com/settings/"));

  EXPECT_TRUE(callback_called);
  EXPECT_FALSE(observer);
}

TEST_F(CrossOriginNavigationObserverTest, NavigationToInvalidUrl) {
  base::MockOnceClosure on_navigated_to_different_origin;
  EXPECT_CALL(on_navigated_to_different_origin, Run);

  CrossOriginNavigationObserver observer(
      web_contents(), web_contents()->GetURL(), /*affiliations=*/{},
      /*psl_extension_list=*/{}, on_navigated_to_different_origin.Get());

  NavigateAndCommit(GURL("about:blank"));
}

TEST_F(CrossOriginNavigationObserverTest,
       NavigationInSameIpOriginDoesNotTriggerCallback) {
  NavigateAndCommit(GURL("http://10.0.0.1:8080/.well-known/change-password"));
  base::MockOnceClosure on_navigated_to_different_origin;
  EXPECT_CALL(on_navigated_to_different_origin, Run).Times(0);

  CrossOriginNavigationObserver observer(
      web_contents(), web_contents()->GetURL(), /*affiliations=*/{},
      /*psl_extension_list=*/{}, on_navigated_to_different_origin.Get());

  NavigateAndCommit(GURL("http://10.0.0.1:8080/settings/"));
  NavigateAndCommit(GURL("http://10.0.0.1:8080/settings/password"));
}

struct NonEtldCrossOriginNavigationTestCase {
  std::string test_name;
  std::string initial_url;
  std::string target_url;
};

class CrossOriginNavigationObserverNonEtldTest
    : public CrossOriginNavigationObserverTest,
      public testing::WithParamInterface<NonEtldCrossOriginNavigationTestCase> {
};

TEST_P(CrossOriginNavigationObserverNonEtldTest,
       NavigationToDifferentOriginTriggersCallback) {
  NavigateAndCommit(GURL(GetParam().initial_url));
  base::MockOnceClosure on_navigated_to_different_origin;
  EXPECT_CALL(on_navigated_to_different_origin, Run);

  CrossOriginNavigationObserver observer(
      web_contents(), web_contents()->GetURL(), /*affiliations=*/{},
      /*psl_extension_list=*/{}, on_navigated_to_different_origin.Get());

  NavigateAndCommit(GURL(GetParam().target_url));
}

INSTANTIATE_TEST_SUITE_P(
    ,
    CrossOriginNavigationObserverNonEtldTest,
    testing::Values(
        NonEtldCrossOriginNavigationTestCase{
            .test_name = "DifferentIpPort",
            .initial_url = "http://10.0.0.1:8080/.well-known/change-password",
            .target_url = "http://10.0.0.1:9999/settings/"},
        NonEtldCrossOriginNavigationTestCase{
            .test_name = "DifferentIpScheme",
            .initial_url = "http://10.0.0.1:8080/.well-known/change-password",
            .target_url = "https://10.0.0.1:8080/settings/"},
        NonEtldCrossOriginNavigationTestCase{
            .test_name = "DifferentIpv6Port",
            .initial_url =
                "http://[2001:db8::1]:8080/.well-known/change-password",
            .target_url = "http://[2001:db8::1]:9999/settings/"},
        NonEtldCrossOriginNavigationTestCase{
            .test_name = "DifferentSingleLabelPort",
            .initial_url = "http://corp-sso/.well-known/change-password",
            .target_url = "http://corp-sso:9999/settings/"}),
    [](const testing::TestParamInfo<NonEtldCrossOriginNavigationTestCase>&
           info) { return info.param.test_name; });
