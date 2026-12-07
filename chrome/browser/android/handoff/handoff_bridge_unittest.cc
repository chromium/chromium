// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/android/handoff/handoff_bridge.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/test/metrics/histogram_tester.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "chrome/test/base/testing_profile.h"
#include "components/autofill/content/browser/test_autofill_client_injector.h"
#include "components/autofill/content/browser/test_autofill_manager_injector.h"
#include "components/autofill/content/browser/test_content_autofill_client.h"
#include "components/autofill/core/browser/autofill_field.h"
#include "components/autofill/core/browser/form_structure.h"
#include "components/autofill/core/browser/foundations/autofill_manager_test_api.h"
#include "components/autofill/core/browser/foundations/test_browser_autofill_manager.h"
#include "components/autofill/core/browser/test_utils/autofill_form_test_util.h"
#include "components/autofill/core/common/autofill_test_util.h"
#include "components/send_tab_to_self/page_context.h"
#include "components/send_tab_to_self/proto_conversions.h"
#include "components/send_tab_to_self/send_tab_to_self_entry.h"
#include "components/sync/protocol/send_tab_to_self_specifics.pb.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace handoff {
namespace {

constexpr char kExtractionOutcomeHistogram[] =
    "Android.Handoff.FormPropagation.ExtractionOutcome";
constexpr char kPayloadSizeHistogram[] =
    "Android.Handoff.FormPropagation.PayloadSizeBytes";

class HandoffBridgeTest : public ChromeRenderViewHostTestHarness {
 protected:
  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    content::RenderFrameHostTester::For(web_contents()->GetPrimaryMainFrame())
        ->InitializeRenderFrameIfNeeded();
  }

  void NavigateAndCommitWithClientUrl(content::WebContents* target_web_contents,
                                      const GURL& url) {
    content::NavigationSimulator::NavigateAndCommitFromBrowser(
        target_web_contents, url);
    autofill::TestContentAutofillClient* client =
        autofill_client_injector_[target_web_contents];
    ASSERT_NE(client, nullptr);
    client->set_last_committed_primary_main_frame_url(url);
  }

  void AddUserEditedField(content::WebContents* target_web_contents,
                          const GURL& url,
                          const std::u16string& id_attribute,
                          const std::u16string& value) {
    auto form_structure =
        std::make_unique<autofill::FormStructure>(autofill::test::GetFormData(
            {.fields = {{.label = u"Label",
                         .name_attribute = u"field",
                         .id_attribute = id_attribute,
                         .value = value,
                         .origin = url::Origin::Create(url)}},
             .url = url.spec()}));
    form_structure->field(0)->AddFieldModifier(autofill::FieldModifier::kUser);
    autofill::TestBrowserAutofillManager* manager =
        autofill_manager_injector_[target_web_contents];
    ASSERT_NE(manager, nullptr);
    autofill::test_api(*manager).AddSeenFormStructure(
        std::move(form_structure));
  }

  // Clear previously seen FormStructures when reusing the same WebContents
  // across subcases in a single test.
  void ClearSeenFormStructures(content::WebContents* target_web_contents) {
    target_web_contents->ForEachRenderFrameHost(
        [this](content::RenderFrameHost* rfh) {
          if (autofill::TestBrowserAutofillManager* manager =
                  autofill_manager_injector_[rfh]) {
            autofill::test_api(*manager).ClearFormStructures();
          }
        });
  }

  autofill::test::AutofillUnitTestEnvironment autofill_test_environment_;
  autofill::TestAutofillClientInjector<autofill::TestContentAutofillClient>
      autofill_client_injector_;
  autofill::TestAutofillManagerInjector<autofill::TestBrowserAutofillManager>
      autofill_manager_injector_;
};

TEST_F(HandoffBridgeTest, NullAndOffTheRecordWebContentsReturnEmpty) {
  {
    base::HistogramTester histogram_tester;
    EXPECT_TRUE(ExtractPageContext(nullptr).empty());
    histogram_tester.ExpectTotalCount(kExtractionOutcomeHistogram, 0);
    histogram_tester.ExpectTotalCount(kPayloadSizeHistogram, 0);
  }

  const GURL kUrl("https://www.example.com/form");
  ASSERT_NO_FATAL_FAILURE(NavigateAndCommitWithClientUrl(web_contents(), kUrl));
  ASSERT_NO_FATAL_FAILURE(
      AddUserEditedField(web_contents(), kUrl, u"email", u"alice@example.com"));
  ASSERT_FALSE(ExtractPageContext(web_contents()).empty());

  Profile* otr_profile =
      profile()->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  std::unique_ptr<content::WebContents> otr_web_contents =
      content::WebContentsTester::CreateTestWebContents(otr_profile, nullptr);
  content::RenderFrameHostTester::For(otr_web_contents->GetPrimaryMainFrame())
      ->InitializeRenderFrameIfNeeded();
  ASSERT_NO_FATAL_FAILURE(
      NavigateAndCommitWithClientUrl(otr_web_contents.get(), kUrl));
  ASSERT_NO_FATAL_FAILURE(AddUserEditedField(otr_web_contents.get(), kUrl,
                                             u"email", u"alice@example.com"));

  {
    base::HistogramTester histogram_tester;
    EXPECT_TRUE(ExtractPageContext(otr_web_contents.get()).empty());
    histogram_tester.ExpectTotalCount(kExtractionOutcomeHistogram, 0);
    histogram_tester.ExpectTotalCount(kPayloadSizeHistogram, 0);
  }
}

TEST_F(HandoffBridgeTest, InvalidUrlAndPendingNavigationReturnEmpty) {
  // 1. Initial pending HTTPS navigation (empty committed URL) records
  // kUrlMismatch.
  auto initial_navigation =
      content::NavigationSimulator::CreateBrowserInitiated(
          GURL("https://www.example.com/initial"), web_contents());
  initial_navigation->Start();
  ASSERT_TRUE(web_contents()->GetLastCommittedURL().is_empty());
  ASSERT_NE(web_contents()->GetLastCommittedURL(),
            web_contents()->GetVisibleURL());
  {
    base::HistogramTester histogram_tester;
    EXPECT_TRUE(ExtractPageContext(web_contents()).empty());
    histogram_tester.ExpectUniqueSample(
        kExtractionOutcomeHistogram, HandoffFormExtractionOutcome::kUrlMismatch,
        1);
    histogram_tester.ExpectTotalCount(kPayloadSizeHistogram, 0);
  }

  // 2. Non-HTTP(S) URL directly exercises SendTabToSelfEntry::IsValidUrl.
  const GURL kChromeUrl("chrome://version");
  ASSERT_NO_FATAL_FAILURE(
      NavigateAndCommitWithClientUrl(web_contents(), kChromeUrl));
  ASSERT_NO_FATAL_FAILURE(AddUserEditedField(web_contents(), kChromeUrl,
                                             u"email", u"alice@example.com"));
  {
    base::HistogramTester histogram_tester;
    EXPECT_TRUE(ExtractPageContext(web_contents()).empty());
    histogram_tester.ExpectTotalCount(kExtractionOutcomeHistogram, 0);
    histogram_tester.ExpectTotalCount(kPayloadSizeHistogram, 0);
  }

  // 3. Valid HTTPS URL succeeds until a pending navigation makes
  // GetVisibleURL() != GetLastCommittedURL().
  const GURL kHttpsUrl("https://www.example.com/form");
  ASSERT_NO_FATAL_FAILURE(
      NavigateAndCommitWithClientUrl(web_contents(), kHttpsUrl));
  ASSERT_NO_FATAL_FAILURE(AddUserEditedField(web_contents(), kHttpsUrl,
                                             u"email", u"alice@example.com"));
  {
    base::HistogramTester histogram_tester;
    std::vector<uint8_t> bytes = ExtractPageContext(web_contents());
    ASSERT_FALSE(bytes.empty());
    histogram_tester.ExpectUniqueSample(
        kExtractionOutcomeHistogram, HandoffFormExtractionOutcome::kPopulatable,
        1);
    histogram_tester.ExpectUniqueSample(kPayloadSizeHistogram, bytes.size(), 1);
  }

  // 4. Pending navigation to a non-HTTP(S) URL does not record kUrlMismatch.
  auto non_http_navigation =
      content::NavigationSimulator::CreateBrowserInitiated(
          GURL("chrome://dino/"), web_contents());
  non_http_navigation->Start();
  ASSERT_NE(web_contents()->GetLastCommittedURL(),
            web_contents()->GetVisibleURL());
  {
    base::HistogramTester histogram_tester;
    EXPECT_TRUE(ExtractPageContext(web_contents()).empty());
    histogram_tester.ExpectTotalCount(kExtractionOutcomeHistogram, 0);
    histogram_tester.ExpectTotalCount(kPayloadSizeHistogram, 0);
  }

  // 5. Pending navigation to another HTTPS URL records kUrlMismatch.
  auto pending_navigation =
      content::NavigationSimulator::CreateBrowserInitiated(
          GURL("https://other.example.com/"), web_contents());
  pending_navigation->Start();
  ASSERT_NE(web_contents()->GetLastCommittedURL(),
            web_contents()->GetVisibleURL());
  {
    base::HistogramTester histogram_tester;
    EXPECT_TRUE(ExtractPageContext(web_contents()).empty());
    histogram_tester.ExpectUniqueSample(
        kExtractionOutcomeHistogram, HandoffFormExtractionOutcome::kUrlMismatch,
        1);
    histogram_tester.ExpectTotalCount(kPayloadSizeHistogram, 0);
  }
}

TEST_F(HandoffBridgeTest, EmptyOrUninteractedFieldsReturnEmpty) {
  base::HistogramTester histogram_tester;
  const GURL kUrl("https://www.example.com/form");
  ASSERT_NO_FATAL_FAILURE(NavigateAndCommitWithClientUrl(web_contents(), kUrl));
  EXPECT_TRUE(ExtractPageContext(web_contents()).empty());

  auto form_structure =
      std::make_unique<autofill::FormStructure>(autofill::test::GetFormData(
          {.fields = {{.id_attribute = u"email",
                       .value = u"prefilled@example.com",
                       .origin = url::Origin::Create(kUrl)}},
           .url = kUrl.spec()}));
  autofill::TestBrowserAutofillManager* manager =
      autofill_manager_injector_[web_contents()];
  ASSERT_NE(manager, nullptr);
  autofill::test_api(*manager).AddSeenFormStructure(std::move(form_structure));

  EXPECT_TRUE(ExtractPageContext(web_contents()).empty());

  ASSERT_NO_FATAL_FAILURE(
      AddUserEditedField(web_contents(), kUrl, u"empty_field", u""));
  EXPECT_TRUE(ExtractPageContext(web_contents()).empty());

  histogram_tester.ExpectUniqueSample(
      kExtractionOutcomeHistogram, HandoffFormExtractionOutcome::kEmptyFormData,
      3);
  histogram_tester.ExpectTotalCount(kPayloadSizeHistogram, 0);
}

TEST_F(HandoffBridgeTest, ContextUrlDropsFragment) {
  const struct {
    const char* committed_url;
    const char* expected_url;
  } kCases[] = {
      {"https://www.example.com/form#section:~:text=hello%20world",
       "https://www.example.com/form"},
      {"https://www.example.com/other#", "https://www.example.com/other"},
  };
  for (const auto& test_case : kCases) {
    const GURL url(test_case.committed_url);
    ASSERT_NO_FATAL_FAILURE(
        NavigateAndCommitWithClientUrl(web_contents(), url));
    ClearSeenFormStructures(web_contents());
    ASSERT_NO_FATAL_FAILURE(
        AddUserEditedField(web_contents(), url, u"name", u"Alice"));

    std::vector<uint8_t> bytes = ExtractPageContext(web_contents());
    ASSERT_FALSE(bytes.empty());
    sync_pb::PageContext proto;
    ASSERT_TRUE(proto.ParseFromArray(bytes.data(), bytes.size()));
    EXPECT_EQ(test_case.expected_url, proto.url());
    EXPECT_EQ(1u, send_tab_to_self::PageContextFromProto(
                      proto, GURL(test_case.expected_url))
                      .form_field_info.fields.size());
  }
}

TEST_F(HandoffBridgeTest, EnforcesMaxPageContextSizeBoundary) {
  // Exact 4096-byte pass vs 4097-byte drop boundary. Starting at 200 ASCII
  // bytes puts all nested length-delimited varints in [128, 16383] (2 bytes),
  // so adding (4096 - size_200) bytes hits 4096 bytes exactly.
  const GURL kExactUrl("https://www.example.com/size0");
  ASSERT_NO_FATAL_FAILURE(
      NavigateAndCommitWithClientUrl(web_contents(), kExactUrl));
  ASSERT_NO_FATAL_FAILURE(AddUserEditedField(web_contents(), kExactUrl, u"bio",
                                             std::u16string(200, u'a')));
  const size_t size_200 = ExtractPageContext(web_contents()).size();
  ASSERT_GT(size_200, 200u);
  ASSERT_LT(size_200, send_tab_to_self::kMaxPageContextSizeBytes);

  const size_t exact_value_len =
      200 + (send_tab_to_self::kMaxPageContextSizeBytes - size_200);
  const GURL kExact4096Url("https://www.example.com/size1");
  ASSERT_NO_FATAL_FAILURE(
      NavigateAndCommitWithClientUrl(web_contents(), kExact4096Url));
  ClearSeenFormStructures(web_contents());
  ASSERT_NO_FATAL_FAILURE(
      AddUserEditedField(web_contents(), kExact4096Url, u"bio",
                         std::u16string(exact_value_len, u'a')));
  {
    base::HistogramTester histogram_tester;
    EXPECT_EQ(send_tab_to_self::kMaxPageContextSizeBytes,
              ExtractPageContext(web_contents()).size());
    histogram_tester.ExpectUniqueSample(
        kExtractionOutcomeHistogram, HandoffFormExtractionOutcome::kPopulatable,
        1);
    histogram_tester.ExpectUniqueSample(
        kPayloadSizeHistogram, send_tab_to_self::kMaxPageContextSizeBytes, 1);
  }

  const GURL kExact4097Url("https://www.example.com/size2");
  ASSERT_NO_FATAL_FAILURE(
      NavigateAndCommitWithClientUrl(web_contents(), kExact4097Url));
  ClearSeenFormStructures(web_contents());
  ASSERT_NO_FATAL_FAILURE(
      AddUserEditedField(web_contents(), kExact4097Url, u"bio",
                         std::u16string(exact_value_len + 1, u'a')));
  {
    base::HistogramTester histogram_tester;
    EXPECT_TRUE(ExtractPageContext(web_contents()).empty());
    histogram_tester.ExpectUniqueSample(
        kExtractionOutcomeHistogram,
        HandoffFormExtractionOutcome::kExceedsMaxPayloadSize, 1);
    histogram_tester.ExpectUniqueSample(
        kPayloadSizeHistogram, send_tab_to_self::kMaxPageContextSizeBytes + 1,
        1);
  }
}

}  // namespace
}  // namespace handoff
