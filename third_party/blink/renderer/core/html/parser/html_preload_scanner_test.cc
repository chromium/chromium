// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/html/parser/html_preload_scanner.h"

#include <memory>
#include <optional>
#include <string_view>
#include <utility>

#include "base/strings/stringprintf.h"
#include "base/test/scoped_feature_list.h"
#include "services/network/public/mojom/web_client_hints_types.mojom-blink.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/platform/web_runtime_features.h"
#include "third_party/blink/renderer/core/css/media_values_cached.h"
#include "third_party/blink/renderer/core/frame/csp/content_security_policy.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/settings.h"
#include "third_party/blink/renderer/core/html/cross_origin_attribute.h"
#include "third_party/blink/renderer/core/html/parser/background_html_scanner.h"
#include "third_party/blink/renderer/core/html/parser/html_parser_options.h"
#include "third_party/blink/renderer/core/html/parser/html_resource_preloader.h"
#include "third_party/blink/renderer/core/html/parser/html_tokenizer.h"
#include "third_party/blink/renderer/core/html/parser/preload_request.h"
#include "third_party/blink/renderer/core/lcp_critical_path_predictor/element_locator.h"
#include "third_party/blink/renderer/core/media_type_names.h"
#include "third_party/blink/renderer/core/testing/page_test_base.h"
#include "third_party/blink/renderer/platform/exported/wrapped_resource_response.h"
#include "third_party/blink/renderer/platform/loader/fetch/client_hints_preferences.h"
#include "third_party/blink/renderer/platform/network/http_names.h"
#include "third_party/blink/renderer/platform/network/http_parsers.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/url_loader_mock_factory.h"
#include "third_party/blink/renderer/platform/testing/url_test_helpers.h"
#include "third_party/blink/renderer/platform/text/segmented_string.h"
#include "third_party/blink/renderer/platform/weborigin/security_origin.h"
#include "third_party/blink/renderer/platform/wtf/text/text_position.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"
#include "third_party/blink/renderer/platform/wtf/wtf_size_t.h"

namespace blink {

struct PreloadScannerTestCase {
  const char* base_url;
  const char* input_html;
  const char* preloaded_url;  // Or nullptr if no preload is expected.
  const char* output_base_url;
  ResourceType type;
  int resource_width;
  ClientHintsPreferences preferences;
};

struct RenderBlockingTestCase {
  const char* base_url;
  const char* input_html;
  RenderBlockingBehavior renderBlocking;
};

struct HTMLPreconnectTestCase {
  const char* base_url;
  const char* input_html;
  const char* preconnected_host;
  CrossOriginAttributeValue cross_origin;
};

struct ReferrerPolicyTestCase {
  const char* base_url;
  const char* input_html;
  const char* preloaded_url;  // Or nullptr if no preload is expected.
  const char* output_base_url;
  ResourceType type;
  int resource_width;
  network::mojom::ReferrerPolicy referrer_policy;
  // Expected referrer header of the preload request, or nullptr if the header
  // shouldn't be checked (and no network request should be created).
  const char* expected_referrer;
};

struct CorsTestCase {
  const char* base_url;
  const char* input_html;
  network::mojom::RequestMode request_mode;
  network::mojom::CredentialsMode credentials_mode;
};

struct CSPTestCase {
  const char* base_url;
  const char* input_html;
  bool should_see_csp_tag;
};

struct NonceTestCase {
  const char* base_url;
  const char* input_html;
  const char* nonce;
};

struct ContextTestCase {
  const char* base_url;
  const char* input_html;
  const char* preloaded_url;  // Or nullptr if no preload is expected.
  bool is_image_set;
};

struct IntegrityTestCase {
  size_t number_of_integrity_metadata_found;
  const char* input_html;
};

struct LazyLoadImageTestCase {
  const char* input_html;
  bool should_preload;
};

struct TokenStreamMatcherTestCase {
  ElementLocator locator;
  const char* input_html;
  const char* potentially_lcp_preload_url;
  bool should_preload;
};


class HTMLMockHTMLResourcePreloader : public ResourcePreloader {
 public:
  explicit HTMLMockHTMLResourcePreloader(const KURL& document_url)
      : document_url_(document_url) {}

  void TakePreloadData(std::unique_ptr<PendingPreloadData> preload_data) {
    preload_data_ = std::move(preload_data);
    TakeAndPreload(preload_data_->requests);
  }

  void PreloadRequestVerification(ResourceType type,
                                  const char* url,
                                  const char* base_url,
                                  int width,
                                  const ClientHintsPreferences& preferences) {
    if (!url) {
      EXPECT_FALSE(preload_request_) << preload_request_->ResourceURL();
      return;
    }
    EXPECT_NE(nullptr, preload_request_.get());
    if (preload_request_) {
      EXPECT_FALSE(preload_request_->IsPreconnect());
      EXPECT_EQ(type, preload_request_->GetResourceType());
      EXPECT_EQ(url, preload_request_->ResourceURL());
      EXPECT_EQ(base_url, preload_request_->BaseURL().GetString());
      EXPECT_EQ(width, preload_request_->GetResourceWidth().value_or(0));

      ClientHintsPreferences preload_preferences;
      for (const auto& value : preload_data_->meta_ch_values) {
        preload_preferences.UpdateFromMetaCH(value.value, document_url_,
                                             nullptr, value.type,
                                             value.is_doc_preloader,
                                             /*is_sync_parser=*/false);
      }
      EXPECT_EQ(preferences.ShouldSend(
                    network::mojom::WebClientHintsType::kDpr_DEPRECATED),
                preload_preferences.ShouldSend(
                    network::mojom::WebClientHintsType::kDpr_DEPRECATED));
      EXPECT_EQ(
          preferences.ShouldSend(network::mojom::WebClientHintsType::kDpr),
          preload_preferences.ShouldSend(
              network::mojom::WebClientHintsType::kDpr));
      EXPECT_EQ(
          preferences.ShouldSend(
              network::mojom::WebClientHintsType::kResourceWidth_DEPRECATED),
          preload_preferences.ShouldSend(
              network::mojom::WebClientHintsType::kResourceWidth_DEPRECATED));
      EXPECT_EQ(preferences.ShouldSend(
                    network::mojom::WebClientHintsType::kResourceWidth),
                preload_preferences.ShouldSend(
                    network::mojom::WebClientHintsType::kResourceWidth));
      EXPECT_EQ(
          preferences.ShouldSend(
              network::mojom::WebClientHintsType::kViewportWidth_DEPRECATED),
          preload_preferences.ShouldSend(
              network::mojom::WebClientHintsType::kViewportWidth_DEPRECATED));
      EXPECT_EQ(preferences.ShouldSend(
                    network::mojom::WebClientHintsType::kViewportWidth),
                preload_preferences.ShouldSend(
                    network::mojom::WebClientHintsType::kViewportWidth));
    }
  }

  void PreloadRequestVerification(
      ResourceType type,
      const char* url,
      const char* base_url,
      int width,
      network::mojom::ReferrerPolicy referrer_policy) {
    PreloadRequestVerification(type, url, base_url, width,
                               ClientHintsPreferences());
    EXPECT_EQ(referrer_policy, preload_request_->GetReferrerPolicy());
  }

  void PreloadRequestVerification(
      ResourceType type,
      const char* url,
      const char* base_url,
      int width,
      network::mojom::ReferrerPolicy referrer_policy,
      Document* document,
      const char* expected_referrer) {
    PreloadRequestVerification(type, url, base_url, width, referrer_policy);
    Resource* resource = preload_request_->Start(document);
    ASSERT_TRUE(resource);
    EXPECT_EQ(expected_referrer,
              resource->GetResourceRequest().ReferrerString());
  }

  void RenderBlockingRequestVerification(
      RenderBlockingBehavior renderBlocking) {
    ASSERT_TRUE(preload_request_);
    EXPECT_EQ(preload_request_->GetRenderBlockingBehavior(), renderBlocking);
  }

  void PreconnectRequestVerification(const String& host,
                                     CrossOriginAttributeValue cross_origin) {
    if (!host.IsNull()) {
      EXPECT_TRUE(preload_request_->IsPreconnect());
      EXPECT_EQ(preload_request_->ResourceURL(), host);
      EXPECT_EQ(preload_request_->CrossOrigin(), cross_origin);
    }
  }

  void CorsRequestVerification(
      Document* document,
      network::mojom::RequestMode request_mode,
      network::mojom::CredentialsMode credentials_mode) {
    ASSERT_TRUE(preload_request_.get());
    Resource* resource = preload_request_->Start(document);
    ASSERT_TRUE(resource);
    EXPECT_EQ(request_mode, resource->GetResourceRequest().GetMode());
    EXPECT_EQ(credentials_mode,
              resource->GetResourceRequest().GetCredentialsMode());
  }

  void NonceRequestVerification(const char* nonce) {
    ASSERT_TRUE(preload_request_.get());
    if (strlen(nonce))
      EXPECT_EQ(nonce, preload_request_->Nonce());
    else
      EXPECT_TRUE(preload_request_->Nonce().empty());
  }

  void ContextVerification(bool is_image_set) {
    ASSERT_TRUE(preload_request_.get());
    EXPECT_EQ(preload_request_->IsImageSetForTestingOnly(), is_image_set);
  }

  void CheckNumberOfIntegrityConstraints(size_t expected) {
    size_t actual = 0;
    if (preload_request_) {
      IntegrityMetadataSet test_set =
          preload_request_->IntegrityMetadataForTestingOnly();
      actual = test_set.hashes.size() + test_set.public_keys.size();
      EXPECT_EQ(expected, actual);
    }
  }

  void LazyLoadImagePreloadVerification(bool expected) {
    if (expected) {
      EXPECT_TRUE(preload_request_.get());
    } else {
      EXPECT_FALSE(preload_request_) << preload_request_->ResourceURL();
    }
  }

  void IsPotentiallyLCPElementFlagVerification(bool expected) {
    EXPECT_EQ(expected, preload_request_->IsPotentiallyLCPElement())
        << preload_request_->ResourceURL();
  }


 protected:
  void Preload(std::unique_ptr<PreloadRequest> preload_request) override {
    preload_request_ = std::move(preload_request);
  }

 private:
  std::unique_ptr<PreloadRequest> preload_request_;
  std::unique_ptr<PendingPreloadData> preload_data_;
  KURL document_url_;
};

class HTMLPreloadScannerTest : public PageTestBase {
 protected:
  enum ViewportState {
    kViewportEnabled,
    kViewportDisabled,
  };

  enum PreloadState {
    kPreloadEnabled,
    kPreloadDisabled,
  };

  std::unique_ptr<MediaValuesCached::MediaValuesCachedData>
  CreateMediaValuesData() {
    auto data = std::make_unique<MediaValuesCached::MediaValuesCachedData>();
    data->viewport_width = 500;
    data->viewport_height = 600;
    data->device_width = 700;
    data->device_height = 800;
    data->device_pixel_ratio = 2.0;
    data->color_bits_per_component = 24;
    data->monochrome_bits_per_component = 0;
    data->primary_pointer_type = mojom::blink::PointerType::kPointerFineType;
    data->three_d_enabled = true;
    data->media_type = media_type_names::kScreen;
    data->strict_mode = true;
    data->display_mode = blink::mojom::DisplayMode::kBrowser;
    return data;
  }

  void RunSetUp(ViewportState viewport_state,
                PreloadState preload_state = kPreloadEnabled,
                network::mojom::ReferrerPolicy document_referrer_policy =
                    network::mojom::ReferrerPolicy::kDefault,
                bool use_secure_document_url = false,
                Vector<ElementLocator> locators = {}) {
    HTMLParserOptions options(&GetDocument());
    KURL document_url = KURL("http://whatever.test/");
    if (use_secure_document_url)
      document_url = KURL("https://whatever.test/");
    NavigateTo(document_url);
    GetDocument().GetSettings()->SetViewportEnabled(viewport_state ==
                                                    kViewportEnabled);
    GetDocument().GetSettings()->SetViewportMetaEnabled(viewport_state ==
                                                        kViewportEnabled);
    GetDocument().GetSettings()->SetDoHtmlPreloadScanning(preload_state ==
                                                          kPreloadEnabled);
    GetFrame().DomWindow()->SetReferrerPolicy(document_referrer_policy);
    scanner_ = std::make_unique<HTMLPreloadScanner>(
        std::make_unique<HTMLTokenizer>(options), document_url,
        std::make_unique<CachedDocumentParameters>(&GetDocument()),
        CreateMediaValuesData(),
        TokenPreloadScanner::ScannerType::kMainDocument,
        /* script_token_scanner=*/nullptr,
        /* take_preload=*/HTMLPreloadScanner::TakePreloadFn(), locators);
  }

  void SetUp() override {
    PageTestBase::SetUp(gfx::Size());
    RunSetUp(kViewportEnabled);
  }

  void Test(PreloadScannerTestCase test_case) {
    SCOPED_TRACE(test_case.input_html);
    HTMLMockHTMLResourcePreloader preloader(GetDocument().Url());
    KURL base_url(test_case.base_url);
    scanner_->AppendToEnd(String(test_case.input_html));
    std::unique_ptr<PendingPreloadData> preload_data = scanner_->Scan(base_url);
    preloader.TakePreloadData(std::move(preload_data));

    preloader.PreloadRequestVerification(
        test_case.type, test_case.preloaded_url, test_case.output_base_url,
        test_case.resource_width, test_case.preferences);
  }

  void Test(RenderBlockingTestCase test_case) {
    SCOPED_TRACE(test_case.input_html);
    RunSetUp(kViewportEnabled, kPreloadEnabled,
             network::mojom::ReferrerPolicy::kDefault, true);
    HTMLMockHTMLResourcePreloader preloader(GetDocument().Url());
    KURL base_url(test_case.base_url);
    scanner_->AppendToEnd(String(test_case.input_html));
    std::unique_ptr<PendingPreloadData> preload_data = scanner_->Scan(base_url);
    preloader.TakePreloadData(std::move(preload_data));
    preloader.RenderBlockingRequestVerification(test_case.renderBlocking);
  }

  void Test(HTMLPreconnectTestCase test_case) {
    HTMLMockHTMLResourcePreloader preloader(GetDocument().Url());
    KURL base_url(test_case.base_url);
    scanner_->AppendToEnd(String(test_case.input_html));
    std::unique_ptr<PendingPreloadData> preload_data = scanner_->Scan(base_url);
    preloader.TakePreloadData(std::move(preload_data));
    preloader.PreconnectRequestVerification(test_case.preconnected_host,
                                            test_case.cross_origin);
  }

  void Test(ReferrerPolicyTestCase test_case) {
    HTMLMockHTMLResourcePreloader preloader(GetDocument().Url());
    KURL base_url(test_case.base_url);
    scanner_->AppendToEnd(String(test_case.input_html));
    std::unique_ptr<PendingPreloadData> preload_data = scanner_->Scan(base_url);
    preloader.TakePreloadData(std::move(preload_data));

    if (test_case.expected_referrer) {
      preloader.PreloadRequestVerification(
          test_case.type, test_case.preloaded_url, test_case.output_base_url,
          test_case.resource_width, test_case.referrer_policy, &GetDocument(),
          test_case.expected_referrer);
    } else {
      preloader.PreloadRequestVerification(
          test_case.type, test_case.preloaded_url, test_case.output_base_url,
          test_case.resource_width, test_case.referrer_policy);
    }
  }

  void Test(CorsTestCase test_case) {
    HTMLMockHTMLResourcePreloader preloader(GetDocument().Url());
    KURL base_url(test_case.base_url);
    scanner_->AppendToEnd(String(test_case.input_html));
    std::unique_ptr<PendingPreloadData> preload_data = scanner_->Scan(base_url);
    preloader.TakePreloadData(std::move(preload_data));
    preloader.CorsRequestVerification(&GetDocument(), test_case.request_mode,
                                      test_case.credentials_mode);
  }

  void Test(CSPTestCase test_case) {
    HTMLMockHTMLResourcePreloader preloader(GetDocument().Url());
    KURL base_url(test_case.base_url);
    scanner_->AppendToEnd(String(test_case.input_html));
    auto data = scanner_->Scan(base_url);
    EXPECT_EQ(test_case.should_see_csp_tag, data->csp_meta_tag_count > 0);
  }

  void Test(NonceTestCase test_case) {
    HTMLMockHTMLResourcePreloader preloader(GetDocument().Url());
    KURL base_url(test_case.base_url);
    scanner_->AppendToEnd(String(test_case.input_html));
    std::unique_ptr<PendingPreloadData> preload_data = scanner_->Scan(base_url);
    preloader.TakePreloadData(std::move(preload_data));
    preloader.NonceRequestVerification(test_case.nonce);
  }

  void Test(ContextTestCase test_case) {
    HTMLMockHTMLResourcePreloader preloader(GetDocument().Url());
    KURL base_url(test_case.base_url);
    scanner_->AppendToEnd(String(test_case.input_html));
    std::unique_ptr<PendingPreloadData> preload_data = scanner_->Scan(base_url);
    preloader.TakePreloadData(std::move(preload_data));

    preloader.ContextVerification(test_case.is_image_set);
  }

  void Test(IntegrityTestCase test_case) {
    SCOPED_TRACE(test_case.input_html);
    HTMLMockHTMLResourcePreloader preloader(GetDocument().Url());
    KURL base_url("http://example.test/");
    scanner_->AppendToEnd(String(test_case.input_html));
    std::unique_ptr<PendingPreloadData> preload_data = scanner_->Scan(base_url);
    preloader.TakePreloadData(std::move(preload_data));

    preloader.CheckNumberOfIntegrityConstraints(
        test_case.number_of_integrity_metadata_found);
  }

  void Test(LazyLoadImageTestCase test_case) {
    SCOPED_TRACE(test_case.input_html);
    HTMLMockHTMLResourcePreloader preloader(GetDocument().Url());
    KURL base_url("http://example.test/");
    scanner_->AppendToEnd(String(test_case.input_html));
    std::unique_ptr<PendingPreloadData> preload_data = scanner_->Scan(base_url);
    preloader.TakePreloadData(std::move(preload_data));
    preloader.LazyLoadImagePreloadVerification(test_case.should_preload);
  }

  void Test(TokenStreamMatcherTestCase test_case) {
    SCOPED_TRACE(test_case.input_html);
    RunSetUp(kViewportEnabled, kPreloadEnabled,
             network::mojom::ReferrerPolicy::kDefault,
             /* use_secure_document_url=*/true, {test_case.locator});
    scanner_->AppendToEnd(String(test_case.input_html));
    std::unique_ptr<PendingPreloadData> preload_data =
        scanner_->Scan(GetDocument().Url());
    int count = 0;
    for (const auto& request_ptr : preload_data->requests) {
      if (request_ptr->IsPotentiallyLCPElement()) {
        EXPECT_EQ(request_ptr->ResourceURL(),
                  String(test_case.potentially_lcp_preload_url));
        count++;
      }
    }

    EXPECT_EQ(test_case.should_preload ? 1 : 0, count);
  }


 protected:
  std::unique_ptr<HTMLPreloadScanner> scanner_;
};

TEST_F(HTMLPreloadScannerTest, testImages) {
  PreloadScannerTestCase test_cases[] = {
      {"http://example.test", "<img src='bla.gif'>", "bla.gif",
       "http://example.test/", ResourceType::kImage, 0},
      {"http://example.test", "<img srcset='bla.gif 320w, blabla.gif 640w'>",
       "blabla.gif", "http://example.test/", ResourceType::kImage, 0},
      {"http://example.test", "<img sizes='50vw' src='bla.gif'>", "bla.gif",
       "http://example.test/", ResourceType::kImage, 250},
      {"http://example.test",
       "<img sizes='50vw' src='bla.gif' srcset='bla2.gif 1x'>", "bla2.gif",
       "http://example.test/", ResourceType::kImage, 250},
      {"http://example.test",
       "<img sizes='50vw' src='bla.gif' srcset='bla2.gif 0.5x'>", "bla.gif",
       "http://example.test/", ResourceType::kImage, 250},
      {"http://example.test",
       "<img sizes='50vw' src='bla.gif' srcset='bla2.gif 100w'>", "bla2.gif",
       "http://example.test/", ResourceType::kImage, 250},
      {"http://example.test",
       "<img sizes='50vw' src='bla.gif' srcset='bla2.gif 100w, bla3.gif 250w'>",
       "bla3.gif", "http://example.test/", ResourceType::kImage, 250},
      {"http://example.test",
       "<img sizes='50vw' src='bla.gif' srcset='bla2.gif 100w, bla3.gif 250w, "
       "bla4.gif 500w'>",
       "bla4.gif", "http://example.test/", ResourceType::kImage, 250},
      {"http://example.test",
       "<img src='bla.gif' srcset='bla2.gif 100w, bla3.gif 250w, bla4.gif "
       "500w' sizes='50vw'>",
       "bla4.gif", "http://example.test/", ResourceType::kImage, 250},
      {"http://example.test",
       "<img src='bla.gif' sizes='50vw' srcset='bla2.gif 100w, bla3.gif 250w, "
       "bla4.gif 500w'>",
       "bla4.gif", "http://example.test/", ResourceType::kImage, 250},
      {"http://example.test",
       "<img sizes='50vw' srcset='bla2.gif 100w, bla3.gif 250w, bla4.gif 500w' "
       "src='bla.gif'>",
       "bla4.gif", "http://example.test/", ResourceType::kImage, 250},
      {"http://example.test",
       "<img srcset='bla2.gif 100w, bla3.gif 250w, bla4.gif 500w' "
       "src='bla.gif' sizes='50vw'>",
       "bla4.gif", "http://example.test/", ResourceType::kImage, 250},
      {"http://example.test",
       "<img srcset='bla2.gif 100w, bla3.gif 250w, bla4.gif 500w' sizes='50vw' "
       "src='bla.gif'>",
       "bla4.gif", "http://example.test/", ResourceType::kImage, 250},
      {"http://example.test",
       "<img src='bla.gif' srcset='bla2.gif 100w, bla3.gif 250w, bla4.gif "
       "500w'>",
       "bla4.gif", "http://example.test/", ResourceType::kImage, 0},
  };

  for (const auto& test_case : test_cases)
    Test(test_case);
}

TEST_F(HTMLPreloadScannerTest, testLinkRelStylesheetDisabled) {
  PreloadScannerTestCase test_cases[] = {
      {"http://example.test", "<link rel=stylesheet href='sheet.css'>",
       "sheet.css", "http://example.test/", ResourceType::kCSSStyleSheet, 0},
      // The real parser does not load disabled stylesheets, so the
      // speculative parser must not fetch them either.
      {"http://example.test", "<link rel=stylesheet href='sheet.css' disabled>",
       nullptr, "http://example.test/", ResourceType::kCSSStyleSheet, 0},
      {"http://example.test",
       "<link rel=stylesheet href='sheet.css' disabled=''>", nullptr,
       "http://example.test/", ResourceType::kCSSStyleSheet, 0},
      // disabled only applies to stylesheets, not to rel=preload.
      {"http://example.test",
       "<link rel=preload as=style href='sheet.css' disabled>", "sheet.css",
       "http://example.test/", ResourceType::kCSSStyleSheet, 0},
  };

  for (const auto& test_case : test_cases) {
    Test(test_case);
  }
}

TEST_F(HTMLPreloadScannerTest, testImageElement) {
  PreloadScannerTestCase test_cases[] = {
      // A bare <image> is rewritten to <img> by the tree builder.
      {"http://example.test", "<image src='bla.gif'>", "bla.gif",
       "http://example.test/", ResourceType::kImage, 0},
      {"http://example.test", "<image srcset='bla.gif 320w, blabla.gif 640w'>",
       "blabla.gif", "http://example.test/", ResourceType::kImage, 0},
      // In SVG/MathML foreign content <image> is not rewritten and has no src
      // loading.
      {"http://example.test", "<svg><image src='bla.gif'></image></svg>",
       nullptr, "http://example.test/", ResourceType::kImage, 0},
      {"http://example.test", "<math><image src='bla.gif'></image></math>",
       nullptr, "http://example.test/", ResourceType::kImage, 0},
      // The rewrite resumes after the foreign content subtree closes.
      {"http://example.test", "<svg></svg><image src='bla.gif'>", "bla.gif",
       "http://example.test/", ResourceType::kImage, 0},
  };

  for (const auto& test_case : test_cases) {
    Test(test_case);
  }
}

TEST_F(HTMLPreloadScannerTest, testSVGImage) {
  PreloadScannerTestCase test_cases[] = {
      // SVG <image> loads via href/xlink:href, not src.
      {"http://example.test", "<svg><image href='bla.gif'></image></svg>",
       "bla.gif", "http://example.test/", ResourceType::kImage, 0},
      {"http://example.test", "<svg><image xlink:href='bla.gif'></image></svg>",
       "bla.gif", "http://example.test/", ResourceType::kImage, 0},
      // href takes precedence over xlink:href regardless of order.
      {"http://example.test",
       "<svg><image href='a.gif' xlink:href='b.gif'></image></svg>", "a.gif",
       "http://example.test/", ResourceType::kImage, 0},
      {"http://example.test",
       "<svg><image xlink:href='b.gif' href='a.gif'></image></svg>", "a.gif",
       "http://example.test/", ResourceType::kImage, 0},
      {"http://example.test", "<svg><image src='bla.gif'></image></svg>",
       nullptr, "http://example.test/", ResourceType::kImage, 0},
      // MathML <image> is an unknown element and does not load.
      {"http://example.test", "<math><image href='bla.gif'></image></math>",
       nullptr, "http://example.test/", ResourceType::kImage, 0},
      // HTML <image> becomes <img>, which has no href attribute.
      {"http://example.test", "<image href='bla.gif'>", nullptr,
       "http://example.test/", ResourceType::kImage, 0},
  };

  for (const auto& test_case : test_cases) {
    Test(test_case);
  }
}

TEST_F(HTMLPreloadScannerTest, testSVGScript) {
  PreloadScannerTestCase test_cases[] = {
      // SVG <script> loads via href/xlink:href, not src.
      {"http://example.test", "<svg><script href='bla.js'></script></svg>",
       "bla.js", "http://example.test/", ResourceType::kScript, 0},
      {"http://example.test",
       "<svg><script xlink:href='bla.js'></script></svg>", "bla.js",
       "http://example.test/", ResourceType::kScript, 0},
      // href takes precedence over xlink:href regardless of order.
      {"http://example.test",
       "<svg><script href='a.js' xlink:href='b.js'></script></svg>", "a.js",
       "http://example.test/", ResourceType::kScript, 0},
      {"http://example.test",
       "<svg><script xlink:href='b.js' href='a.js'></script></svg>", "a.js",
       "http://example.test/", ResourceType::kScript, 0},
      {"http://example.test", "<svg><script src='bla.js'></script></svg>",
       nullptr, "http://example.test/", ResourceType::kScript, 0},
      // HTML <script> has no href attribute.
      {"http://example.test", "<script href='bla.js'></script>", nullptr,
       "http://example.test/", ResourceType::kScript, 0},
      {"http://example.test", "<svg></svg><script src='bla.js'></script>",
       "bla.js", "http://example.test/", ResourceType::kScript, 0},
  };

  for (const auto& test_case : test_cases) {
    Test(test_case);
  }
}

TEST_F(HTMLPreloadScannerTest, testMathScript) {
  PreloadScannerTestCase test_cases[] = {
      // MathML script is an unknown element and does not load.
      {"http://example.test", "<math><script src='bla.js'></script></math>",
       nullptr, "http://example.test/", ResourceType::kScript, 0},
      {"http://example.test",
       "<math><font><script src='bla.js'></script></font></math>", nullptr,
       "http://example.test/", ResourceType::kScript, 0},
      // <font> with face/color/size breaks out of foreign content, making
      // the script an HTML script.
      {"http://example.test",
       "<math><font face=''><script src='bla.js'></script></font></math>",
       "bla.js", "http://example.test/", ResourceType::kScript, 0},
      {"http://example.test",
       "<math><font color='red'><script src='bla.js'></script></font></math>",
       "bla.js", "http://example.test/", ResourceType::kScript, 0},
      // Other HTML breakout tags work the same way.
      {"http://example.test",
       "<math><div><script src='bla.js'></script></div></math>", "bla.js",
       "http://example.test/", ResourceType::kScript, 0},
      {"http://example.test", "<math><img src='bla.gif'></math>", "bla.gif",
       "http://example.test/", ResourceType::kImage, 0},
      {"http://example.test", "<math></math><script src='bla.js'></script>",
       "bla.js", "http://example.test/", ResourceType::kScript, 0},
  };

  for (const auto& test_case : test_cases) {
    Test(test_case);
  }
}

TEST_F(HTMLPreloadScannerTest, testPreloadScannerImprovementsDisabled) {
  ScopedPreloadScannerImprovementsForTest scoped_feature(false);
  PreloadScannerTestCase test_cases[] = {
      {"http://example.test", "<image src='bla.gif'>", "bla.gif",
       "http://example.test/", ResourceType::kImage, 0},
      {"http://example.test", "<svg><image href='bla.gif'></image></svg>",
       "bla.gif", "http://example.test/", ResourceType::kImage, 0},
      {"http://example.test", "<svg></svg><image src='bla.gif'>", "bla.gif",
       "http://example.test/", ResourceType::kImage, 0},
      {"http://example.test", "<svg><script src='bla.js'></script></svg>",
       "bla.js", "http://example.test/", ResourceType::kScript, 0},
      {"http://example.test", "<math><script src='bla.js'></script></math>",
       "bla.js", "http://example.test/", ResourceType::kScript, 0},
  };

  for (const auto& test_case : test_cases) {
    Test(test_case);
  }
}

TEST_F(HTMLPreloadScannerTest, testImagesWithViewport) {
  PreloadScannerTestCase test_cases[] = {
      {"http://example.test",
       "<meta name=viewport content='width=160'><img srcset='bla.gif 320w, "
       "blabla.gif 640w'>",
       "bla.gif", "http://example.test/", ResourceType::kImage, 0},
      {"http://example.test", "<img src='bla.gif'>", "bla.gif",
       "http://example.test/", ResourceType::kImage, 0},
      {"http://example.test", "<img sizes='50vw' src='bla.gif'>", "bla.gif",
       "http://example.test/", ResourceType::kImage, 80},
      {"http://example.test",
       "<img sizes='50vw' src='bla.gif' srcset='bla2.gif 1x'>", "bla2.gif",
       "http://example.test/", ResourceType::kImage, 80},
      {"http://example.test",
       "<img sizes='50vw' src='bla.gif' srcset='bla2.gif 0.5x'>", "bla.gif",
       "http://example.test/", ResourceType::kImage, 80},
      {"http://example.test",
       "<img sizes='50vw' src='bla.gif' srcset='bla2.gif 160w'>", "bla2.gif",
       "http://example.test/", ResourceType::kImage, 80},
      {"http://example.test",
       "<img sizes='50vw' src='bla.gif' srcset='bla2.gif 160w, bla3.gif 250w'>",
       "bla2.gif", "http://example.test/", ResourceType::kImage, 80},
      {"http://example.test",
       "<img sizes='50vw' src='bla.gif' srcset='bla2.gif 160w, bla3.gif 250w, "
       "bla4.gif 500w'>",
       "bla2.gif", "http://example.test/", ResourceType::kImage, 80},
      {"http://example.test",
       "<img src='bla.gif' srcset='bla2.gif 160w, bla3.gif 250w, bla4.gif "
       "500w' sizes='50vw'>",
       "bla2.gif", "http://example.test/", ResourceType::kImage, 80},
      {"http://example.test",
       "<img src='bla.gif' sizes='50vw' srcset='bla2.gif 160w, bla3.gif 250w, "
       "bla4.gif 500w'>",
       "bla2.gif", "http://example.test/", ResourceType::kImage, 80},
      {"http://example.test",
       "<img sizes='50vw' srcset='bla2.gif 160w, bla3.gif 250w, bla4.gif 500w' "
       "src='bla.gif'>",
       "bla2.gif", "http://example.test/", ResourceType::kImage, 80},
      {"http://example.test",
       "<img srcset='bla2.gif 160w, bla3.gif 250w, bla4.gif 500w' "
       "src='bla.gif' sizes='50vw'>",
       "bla2.gif", "http://example.test/", ResourceType::kImage, 80},
      {"http://example.test",
       "<img srcset='bla2.gif 160w, bla3.gif 250w, bla4.gif 500w' sizes='50vw' "
       "src='bla.gif'>",
       "bla2.gif", "http://example.test/", ResourceType::kImage, 80},
  };

  for (const auto& test_case : test_cases)
    Test(test_case);
}

TEST_F(HTMLPreloadScannerTest, testImagesWithViewportDeviceWidth) {
  PreloadScannerTestCase test_cases[] = {
      {"http://example.test",
       "<meta name=viewport content='width=device-width'><img srcset='bla.gif "
       "320w, blabla.gif 640w'>",
       "blabla.gif", "http://example.test/", ResourceType::kImage, 0},
      {"http://example.test", "<img src='bla.gif'>", "bla.gif",
       "http://example.test/", ResourceType::kImage, 0},
      {"http://example.test", "<img sizes='50vw' src='bla.gif'>", "bla.gif",
       "http://example.test/", ResourceType::kImage, 350},
      {"http://example.test",
       "<img sizes='50vw' src='bla.gif' srcset='bla2.gif 1x'>", "bla2.gif",
       "http://example.test/", ResourceType::kImage, 350},
      {"http://example.test",
       "<img sizes='50vw' src='bla.gif' srcset='bla2.gif 0.5x'>", "bla.gif",
       "http://example.test/", ResourceType::kImage, 350},
      {"http://example.test",
       "<img sizes='50vw' src='bla.gif' srcset='bla2.gif 160w'>", "bla2.gif",
       "http://example.test/", ResourceType::kImage, 350},
      {"http://example.test",
       "<img sizes='50vw' src='bla.gif' srcset='bla2.gif 160w, bla3.gif 250w'>",
       "bla3.gif", "http://example.test/", ResourceType::kImage, 350},
      {"http://example.test",
       "<img sizes='50vw' src='bla.gif' srcset='bla2.gif 160w, bla3.gif 250w, "
       "bla4.gif 500w'>",
       "bla4.gif", "http://example.test/", ResourceType::kImage, 350},
      {"http://example.test",
       "<img src='bla.gif' srcset='bla2.gif 160w, bla3.gif 250w, bla4.gif "
       "500w' sizes='50vw'>",
       "bla4.gif", "http://example.test/", ResourceType::kImage, 350},
      {"http://example.test",
       "<img src='bla.gif' sizes='50vw' srcset='bla2.gif 160w, bla3.gif 250w, "
       "bla4.gif 500w'>",
       "bla4.gif", "http://example.test/", ResourceType::kImage, 350},
      {"http://example.test",
       "<img sizes='50vw' srcset='bla2.gif 160w, bla3.gif 250w, bla4.gif 500w' "
       "src='bla.gif'>",
       "bla4.gif", "http://example.test/", ResourceType::kImage, 350},
      {"http://example.test",
       "<img srcset='bla2.gif 160w, bla3.gif 250w, bla4.gif 500w' "
       "src='bla.gif' sizes='50vw'>",
       "bla4.gif", "http://example.test/", ResourceType::kImage, 350},
      {"http://example.test",
       "<img srcset='bla2.gif 160w, bla3.gif 250w, bla4.gif 500w' sizes='50vw' "
       "src='bla.gif'>",
       "bla4.gif", "http://example.test/", ResourceType::kImage, 350},
  };

  for (const auto& test_case : test_cases)
    Test(test_case);
}

TEST_F(HTMLPreloadScannerTest, testImagesWithViewportDisabled) {
  RunSetUp(kViewportDisabled);
  PreloadScannerTestCase test_cases[] = {
      {"http://example.test",
       "<meta name=viewport content='width=160'><img src='bla.gif'>", "bla.gif",
       "http://example.test/", ResourceType::kImage, 0},
      {"http://example.test", "<img srcset='bla.gif 320w, blabla.gif 640w'>",
       "blabla.gif", "http://example.test/", ResourceType::kImage, 0},
      {"http://example.test", "<img sizes='50vw' src='bla.gif'>", "bla.gif",
       "http://example.test/", ResourceType::kImage, 250},
      {"http://example.test",
       "<img sizes='50vw' src='bla.gif' srcset='bla2.gif 1x'>", "bla2.gif",
       "http://example.test/", ResourceType::kImage, 250},
      {"http://example.test",
       "<img sizes='50vw' src='bla.gif' srcset='bla2.gif 0.5x'>", "bla.gif",
       "http://example.test/", ResourceType::kImage, 250},
      {"http://example.test",
       "<img sizes='50vw' src='bla.gif' srcset='bla2.gif 100w'>", "bla2.gif",
       "http://example.test/", ResourceType::kImage, 250},
      {"http://example.test",
       "<img sizes='50vw' src='bla.gif' srcset='bla2.gif 100w, bla3.gif 250w'>",
       "bla3.gif", "http://example.test/", ResourceType::kImage, 250},
      {"http://example.test",
       "<img sizes='50vw' src='bla.gif' srcset='bla2.gif 100w, bla3.gif 250w, "
       "bla4.gif 500w'>",
       "bla4.gif", "http://example.test/", ResourceType::kImage, 250},
      {"http://example.test",
       "<img src='bla.gif' srcset='bla2.gif 100w, bla3.gif 250w, bla4.gif "
       "500w' sizes='50vw'>",
       "bla4.gif", "http://example.test/", ResourceType::kImage, 250},
      {"http://example.test",
       "<img src='bla.gif' sizes='50vw' srcset='bla2.gif 100w, bla3.gif 250w, "
       "bla4.gif 500w'>",
       "bla4.gif", "http://example.test/", ResourceType::kImage, 250},
      {"http://example.test",
       "<img sizes='50vw' srcset='bla2.gif 100w, bla3.gif 250w, bla4.gif 500w' "
       "src='bla.gif'>",
       "bla4.gif", "http://example.test/", ResourceType::kImage, 250},
      {"http://example.test",
       "<img srcset='bla2.gif 100w, bla3.gif 250w, bla4.gif 500w' "
       "src='bla.gif' sizes='50vw'>",
       "bla4.gif", "http://example.test/", ResourceType::kImage, 250},
      {"http://example.test",
       "<img srcset='bla2.gif 100w, bla3.gif 250w, bla4.gif 500w' sizes='50vw' "
       "src='bla.gif'>",
       "bla4.gif", "http://example.test/", ResourceType::kImage, 250},
  };

  for (const auto& test_case : test_cases)
    Test(test_case);
}

TEST_F(HTMLPreloadScannerTest, testViewportNoContent) {
  PreloadScannerTestCase test_cases[] = {
      {"http://example.test",
       "<meta name=viewport><img srcset='bla.gif 320w, blabla.gif 640w'>",
       "blabla.gif", "http://example.test/", ResourceType::kImage, 0},
      {"http://example.test",
       "<meta name=viewport content=sdkbsdkjnejjha><img srcset='bla.gif 320w, "
       "blabla.gif 640w'>",
       "blabla.gif", "http://example.test/", ResourceType::kImage, 0},
  };

  for (const auto& test_case : test_cases)
    Test(test_case);
}

TEST_F(HTMLPreloadScannerTest, testMetaAcceptCH) {
  ClientHintsPreferences dpr_DEPRECATED;
  ClientHintsPreferences dpr;
  ClientHintsPreferences resource_width_DEPRECATED;
  ClientHintsPreferences resource_width;
  ClientHintsPreferences all;
  ClientHintsPreferences viewport_width_DEPRECATED;
  ClientHintsPreferences viewport_width;
  dpr_DEPRECATED.SetShouldSend(
      network::mojom::WebClientHintsType::kDpr_DEPRECATED);
  dpr.SetShouldSend(network::mojom::WebClientHintsType::kDpr);
  all.SetShouldSend(network::mojom::WebClientHintsType::kDpr_DEPRECATED);
  all.SetShouldSend(network::mojom::WebClientHintsType::kDpr);
  resource_width_DEPRECATED.SetShouldSend(
      network::mojom::WebClientHintsType::kResourceWidth_DEPRECATED);
  resource_width.SetShouldSend(
      network::mojom::WebClientHintsType::kResourceWidth);
  all.SetShouldSend(
      network::mojom::WebClientHintsType::kResourceWidth_DEPRECATED);
  all.SetShouldSend(network::mojom::WebClientHintsType::kResourceWidth);
  viewport_width_DEPRECATED.SetShouldSend(
      network::mojom::WebClientHintsType::kViewportWidth_DEPRECATED);
  viewport_width.SetShouldSend(
      network::mojom::WebClientHintsType::kViewportWidth);
  all.SetShouldSend(
      network::mojom::WebClientHintsType::kViewportWidth_DEPRECATED);
  all.SetShouldSend(network::mojom::WebClientHintsType::kViewportWidth);
  PreloadScannerTestCase test_cases[] = {
      {"http://example.test",
       "<meta http-equiv='accept-ch' content='bla'><img srcset='bla.gif 320w, "
       "blabla.gif 640w'>",
       "blabla.gif", "http://example.test/", ResourceType::kImage, 0},
      {"http://example.test",
       "<meta http-equiv='accept-ch' content='dprw'><img srcset='bla.gif 320w, "
       "blabla.gif 640w'>",
       "blabla.gif", "http://example.test/", ResourceType::kImage, 0},
      {"http://example.test",
       "<meta http-equiv='accept-ch'><img srcset='bla.gif 320w, blabla.gif "
       "640w'>",
       "blabla.gif", "http://example.test/", ResourceType::kImage, 0},
      {"http://example.test",
       "<meta http-equiv='accept-ch' content='dpr  '><img srcset='bla.gif "
       "320w, blabla.gif 640w'>",
       "blabla.gif", "http://example.test/", ResourceType::kImage, 0,
       dpr_DEPRECATED},
      {"http://example.test",
       "<meta http-equiv='accept-ch' content='sec-ch-dpr  '><img "
       "srcset='bla.gif 320w, blabla.gif 640w'>",
       "blabla.gif", "http://example.test/", ResourceType::kImage, 0, dpr},
      {"http://example.test",
       "<meta http-equiv='accept-ch' content='bla,dpr  '><img srcset='bla.gif "
       "320w, blabla.gif 640w'>",
       "blabla.gif", "http://example.test/", ResourceType::kImage, 0,
       dpr_DEPRECATED},
      {"http://example.test",
       "<meta http-equiv='accept-ch' content='bla,sec-ch-dpr  '><img "
       "srcset='bla.gif 320w, blabla.gif 640w'>",
       "blabla.gif", "http://example.test/", ResourceType::kImage, 0, dpr},
      {"http://example.test",
       "<meta http-equiv='accept-ch' content='  width  '><img sizes='100vw' "
       "srcset='bla.gif 320w, blabla.gif 640w'>",
       "blabla.gif", "http://example.test/", ResourceType::kImage, 500,
       resource_width_DEPRECATED},
      {"http://example.test",
       "<meta http-equiv='accept-ch' content='  sec-ch-width  '><img "
       "sizes='100vw' srcset='bla.gif 320w, blabla.gif 640w'>",
       "blabla.gif", "http://example.test/", ResourceType::kImage, 500,
       resource_width},
      {"http://example.test",
       "<meta http-equiv='accept-ch' content='  width  , wutever'><img "
       "sizes='300px' srcset='bla.gif 320w, blabla.gif 640w'>",
       "blabla.gif", "http://example.test/", ResourceType::kImage, 300,
       resource_width_DEPRECATED},
      {"http://example.test",
       "<meta http-equiv='accept-ch' content='  sec-ch-width  , wutever'><img "
       "sizes='300px' srcset='bla.gif 320w, blabla.gif 640w'>",
       "blabla.gif", "http://example.test/", ResourceType::kImage, 300,
       resource_width},
      {"http://example.test",
       "<meta http-equiv='accept-ch' content='  viewport-width  '><img "
       "srcset='bla.gif 320w, blabla.gif 640w'>",
       "blabla.gif", "http://example.test/", ResourceType::kImage, 0,
       viewport_width_DEPRECATED},
      {"http://example.test",
       "<meta http-equiv='accept-ch' content='  sec-ch-viewport-width  '><img "
       "srcset='bla.gif 320w, blabla.gif 640w'>",
       "blabla.gif", "http://example.test/", ResourceType::kImage, 0,
       viewport_width},
      {"http://example.test",
       "<meta http-equiv='accept-ch' content='  viewport-width  , "
       "wutever'><img srcset='bla.gif 320w, blabla.gif 640w'>",
       "blabla.gif", "http://example.test/", ResourceType::kImage, 0,
       viewport_width_DEPRECATED},
      {"http://example.test",
       "<meta http-equiv='accept-ch' content='  sec-ch-viewport-width  , "
       "wutever'><img srcset='bla.gif 320w, blabla.gif 640w'>",
       "blabla.gif", "http://example.test/", ResourceType::kImage, 0,
       viewport_width},
      {"http://example.test",
       "<meta http-equiv='accept-ch' content='  viewport-width  ,width, "
       "wutever, dpr , sec-ch-dpr,sec-ch-viewport-width,   sec-ch-width '><img "
       "sizes='90vw' srcset='bla.gif 320w, blabla.gif 640w'>",
       "blabla.gif", "http://example.test/", ResourceType::kImage, 450, all},
  };

  for (const auto& test_case : test_cases) {
    RunSetUp(kViewportDisabled, kPreloadEnabled,
             network::mojom::ReferrerPolicy::kDefault,
             true /* use_secure_document_url */);
    Test(test_case);
  }
}

TEST_F(HTMLPreloadScannerTest, testMetaAcceptCHInsecureDocument) {
  ClientHintsPreferences all;
  all.SetShouldSend(network::mojom::WebClientHintsType::kDpr_DEPRECATED);
  all.SetShouldSend(network::mojom::WebClientHintsType::kDpr);
  all.SetShouldSend(
      network::mojom::WebClientHintsType::kResourceWidth_DEPRECATED);
  all.SetShouldSend(network::mojom::WebClientHintsType::kResourceWidth);
  all.SetShouldSend(
      network::mojom::WebClientHintsType::kViewportWidth_DEPRECATED);
  all.SetShouldSend(network::mojom::WebClientHintsType::kViewportWidth);

  const PreloadScannerTestCase expect_no_client_hint = {
      "http://example.test",
      "<meta http-equiv='accept-ch' content='  viewport-width  ,width, "
      "wutever, dpr  '><img sizes='90vw' srcset='bla.gif 320w, blabla.gif "
      "640w'>",
      "blabla.gif",
      "http://example.test/",
      ResourceType::kImage,
      450};

  const PreloadScannerTestCase expect_client_hint = {
      "http://example.test",
      "<meta http-equiv='accept-ch' content='  viewport-width  ,width, "
      "wutever, dpr,   sec-ch-viewport-width  ,sec-ch-width, wutever2, "
      "sec-ch-dpr  '><img sizes='90vw' srcset='bla.gif 320w, blabla.gif 640w'>",
      "blabla.gif",
      "http://example.test/",
      ResourceType::kImage,
      450,
      all};

  // For an insecure document, client hint should not be attached.
  RunSetUp(kViewportDisabled, kPreloadEnabled,
           network::mojom::ReferrerPolicy::kDefault,
           false /* use_secure_document_url */);
  Test(expect_no_client_hint);

  // For a secure document, client hint should be attached.
  RunSetUp(kViewportDisabled, kPreloadEnabled,
           network::mojom::ReferrerPolicy::kDefault,
           true /* use_secure_document_url */);
  Test(expect_client_hint);
}

TEST_F(HTMLPreloadScannerTest, testRenderBlocking) {
  RenderBlockingTestCase test_cases[] = {
      {"http://example.test", "<link rel=preload href='bla.gif' as=image>",
       RenderBlockingBehavior::kNonBlocking},
      {"http://example.test",
       "<script type='module' src='test.js' defer></script>",
       RenderBlockingBehavior::kNonBlocking},
      {"http://example.test",
       "<script type='module' src='test.js' async></script>",
       RenderBlockingBehavior::kPotentiallyBlocking},
      {"http://example.test",
       "<script type='module' src='test.js' defer blocking='render'></script>",
       RenderBlockingBehavior::kBlocking},
      {"http://example.test", "<script src='test.js'></script>",
       RenderBlockingBehavior::kBlocking},
      {"http://example.test", "<body><script src='test.js'></script></body>",
       RenderBlockingBehavior::kInBodyParserBlocking},
      {"http://example.test", "<script src='test.js' disabled></script>",
       RenderBlockingBehavior::kBlocking},
      {"http://example.test", "<link rel=stylesheet href=http://example2.test>",
       RenderBlockingBehavior::kBlocking},
      {"http://example.test",
       "<body><link rel=stylesheet href=http://example2.test></body>",
       RenderBlockingBehavior::kInBodyParserBlocking},
  };

  for (const auto& test_case : test_cases) {
    Test(test_case);
  }
}

TEST_F(HTMLPreloadScannerTest, testPreconnect) {
  HTMLPreconnectTestCase test_cases[] = {
      {"http://example.test", "<link rel=preconnect href=http://example2.test>",
       "http://example2.test", kCrossOriginAttributeNotSet},
      {"http://example.test",
       "<link rel=preconnect href=http://example2.test crossorigin=anonymous>",
       "http://example2.test", kCrossOriginAttributeAnonymous},
      {"http://example.test",
       "<link rel=preconnect href=http://example2.test "
       "crossorigin='use-credentials'>",
       "http://example2.test", kCrossOriginAttributeUseCredentials},
      {"http://example.test",
       "<link rel=preconnected href=http://example2.test "
       "crossorigin='use-credentials'>",
       nullptr, kCrossOriginAttributeNotSet},
      {"http://example.test",
       "<link rel=preconnect href=ws://example2.test "
       "crossorigin='use-credentials'>",
       nullptr, kCrossOriginAttributeNotSet},
  };

  for (const auto& test_case : test_cases)
    Test(test_case);
}

TEST_F(HTMLPreloadScannerTest, testDisables) {
  RunSetUp(kViewportEnabled, kPreloadDisabled);

  PreloadScannerTestCase test_cases[] = {
      {"http://example.test", "<img src='bla.gif'>"},
  };

  for (const auto& test_case : test_cases)
    Test(test_case);
}

TEST_F(HTMLPreloadScannerTest, testPicture) {
  PreloadScannerTestCase test_cases[] = {
      {"http://example.test",
       "<picture><source srcset='srcset_bla.gif'><img src='bla.gif'></picture>",
       "srcset_bla.gif", "http://example.test/", ResourceType::kImage, 0},
      {"http://example.test",
       "<picture><source srcset='srcset_bla.gif' type=''><img "
       "src='bla.gif'></picture>",
       "srcset_bla.gif", "http://example.test/", ResourceType::kImage, 0},
      {"http://example.test",
       "<picture><source sizes='50vw' srcset='srcset_bla.gif'><img "
       "src='bla.gif'></picture>",
       "srcset_bla.gif", "http://example.test/", ResourceType::kImage, 250},
      {"http://example.test",
       "<picture><source sizes='50vw' srcset='srcset_bla.gif'><img "
       "sizes='50vw' src='bla.gif'></picture>",
       "srcset_bla.gif", "http://example.test/", ResourceType::kImage, 250},
      {"http://example.test",
       "<picture><source srcset='srcset_bla.gif' sizes='50vw'><img "
       "sizes='50vw' src='bla.gif'></picture>",
       "srcset_bla.gif", "http://example.test/", ResourceType::kImage, 250},
      {"http://example.test",
       "<picture><source srcset='srcset_bla.gif'><img sizes='50vw' "
       "src='bla.gif'></picture>",
       "srcset_bla.gif", "http://example.test/", ResourceType::kImage, 0},
      {"http://example.test",
       "<picture><source media='(max-width: 900px)' "
       "srcset='srcset_bla.gif'><img sizes='50vw' srcset='bla.gif "
       "500w'></picture>",
       "srcset_bla.gif", "http://example.test/", ResourceType::kImage, 0},
      {"http://example.test",
       "<picture><source media='(max-width: 400px)' "
       "srcset='srcset_bla.gif'><img sizes='50vw' srcset='bla.gif "
       "500w'></picture>",
       "bla.gif", "http://example.test/", ResourceType::kImage, 250},
      {"http://example.test",
       "<picture><source type='image/webp' srcset='srcset_bla.gif'><img "
       "sizes='50vw' srcset='bla.gif 500w'></picture>",
       "srcset_bla.gif", "http://example.test/", ResourceType::kImage, 0},
      {"http://example.test",
       "<picture><source type='image/jp2' srcset='srcset_bla.gif'><img "
       "sizes='50vw' srcset='bla.gif 500w'></picture>",
       "bla.gif", "http://example.test/", ResourceType::kImage, 250},
      {"http://example.test",
       "<picture><source media='(max-width: 900px)' type='image/jp2' "
       "srcset='srcset_bla.gif'><img sizes='50vw' srcset='bla.gif "
       "500w'></picture>",
       "bla.gif", "http://example.test/", ResourceType::kImage, 250},
      {"http://example.test",
       "<picture><source type='image/webp' media='(max-width: 400px)' "
       "srcset='srcset_bla.gif'><img sizes='50vw' srcset='bla.gif "
       "500w'></picture>",
       "bla.gif", "http://example.test/", ResourceType::kImage, 250},
      {"http://example.test",
       "<picture><source type='image/jp2' media='(max-width: 900px)' "
       "srcset='srcset_bla.gif'><img sizes='50vw' srcset='bla.gif "
       "500w'></picture>",
       "bla.gif", "http://example.test/", ResourceType::kImage, 250},
      {"http://example.test",
       "<picture><source media='(max-width: 400px)' type='image/webp' "
       "srcset='srcset_bla.gif'><img sizes='50vw' srcset='bla.gif "
       "500w'></picture>",
       "bla.gif", "http://example.test/", ResourceType::kImage, 250},
  };

  for (const auto& test_case : test_cases)
    Test(test_case);
}

TEST_F(HTMLPreloadScannerTest, testPictureVoidChildren) {
  PreloadScannerTestCase test_cases[] = {
      // Void elements cannot contain the <img>, so it remains a direct
      // <picture> child and uses the picked <source>.
      {"http://example.test",
       "<picture><source srcset='srcset_bla.gif'><br><img "
       "src='bla.gif'></picture>",
       "srcset_bla.gif", "http://example.test/", ResourceType::kImage, 0},
      {"http://example.test",
       "<picture><source srcset='srcset_bla.gif'><br><img></picture>",
       "srcset_bla.gif", "http://example.test/", ResourceType::kImage, 0},
      {"http://example.test",
       "<picture><source srcset='srcset_bla.gif'><wbr><img "
       "src='bla.gif'></picture>",
       "srcset_bla.gif", "http://example.test/", ResourceType::kImage, 0},
      // A non-void element may contain the <img>, so the scanner
      // conservatively stops treating it as a picture child.
      {"http://example.test",
       "<picture><source srcset='srcset_bla.gif'><div><img "
       "src='bla.gif'></div></picture>",
       "bla.gif", "http://example.test/", ResourceType::kImage, 0},
  };

  for (const auto& test_case : test_cases) {
    Test(test_case);
  }
}

TEST_F(HTMLPreloadScannerTest, testContext) {
  ContextTestCase test_cases[] = {
      {"http://example.test",
       "<picture><source srcset='srcset_bla.gif'><img src='bla.gif'></picture>",
       "srcset_bla.gif", true},
      {"http://example.test", "<img src='bla.gif'>", "bla.gif", false},
      {"http://example.test", "<img srcset='bla.gif'>", "bla.gif", true},
  };

  for (const auto& test_case : test_cases)
    Test(test_case);
}

TEST_F(HTMLPreloadScannerTest, testReferrerPolicy) {
  ReferrerPolicyTestCase test_cases[] = {
      {"http://example.test", "<img src='bla.gif'/>", "bla.gif",
       "http://example.test/", ResourceType::kImage, 0,
       network::mojom::ReferrerPolicy::kDefault},
      {"http://example.test", "<img referrerpolicy='origin' src='bla.gif'/>",
       "bla.gif", "http://example.test/", ResourceType::kImage, 0,
       network::mojom::ReferrerPolicy::kOrigin, nullptr},
      {"http://example.test",
       "<meta name='referrer' content='not-a-valid-policy'><img "
       "src='bla.gif'/>",
       "bla.gif", "http://example.test/", ResourceType::kImage, 0,
       network::mojom::ReferrerPolicy::kDefault, nullptr},
      {"http://example.test",
       "<img referrerpolicy='origin' referrerpolicy='origin-when-cross-origin' "
       "src='bla.gif'/>",
       "bla.gif", "http://example.test/", ResourceType::kImage, 0,
       network::mojom::ReferrerPolicy::kOrigin, nullptr},
      {"http://example.test",
       "<img referrerpolicy='not-a-valid-policy' src='bla.gif'/>", "bla.gif",
       "http://example.test/", ResourceType::kImage, 0,
       network::mojom::ReferrerPolicy::kDefault, nullptr},
      {"http://example.test",
       "<link rel=preload as=image referrerpolicy='origin-when-cross-origin' "
       "href='bla.gif'/>",
       "bla.gif", "http://example.test/", ResourceType::kImage, 0,
       network::mojom::ReferrerPolicy::kOriginWhenCrossOrigin, nullptr},
      {"http://example.test",
       "<link rel=preload as=image referrerpolicy='same-origin' "
       "href='bla.gif'/>",
       "bla.gif", "http://example.test/", ResourceType::kImage, 0,
       network::mojom::ReferrerPolicy::kSameOrigin, nullptr},
      {"http://example.test",
       "<link rel=preload as=image referrerpolicy='strict-origin' "
       "href='bla.gif'/>",
       "bla.gif", "http://example.test/", ResourceType::kImage, 0,
       network::mojom::ReferrerPolicy::kStrictOrigin, nullptr},
      {"http://example.test",
       "<link rel=preload as=image "
       "referrerpolicy='strict-origin-when-cross-origin' "
       "href='bla.gif'/>",
       "bla.gif", "http://example.test/", ResourceType::kImage, 0,
       network::mojom::ReferrerPolicy::kStrictOriginWhenCrossOrigin, nullptr},
      {"http://example.test",
       "<link rel='stylesheet' href='sheet.css' type='text/css'>", "sheet.css",
       "http://example.test/", ResourceType::kCSSStyleSheet, 0,
       network::mojom::ReferrerPolicy::kDefault, nullptr},
      {"http://example.test",
       "<link rel=preload as=image referrerpolicy='origin' "
       "referrerpolicy='origin-when-cross-origin' href='bla.gif'/>",
       "bla.gif", "http://example.test/", ResourceType::kImage, 0,
       network::mojom::ReferrerPolicy::kOrigin, nullptr},
      {"http://example.test",
       "<meta name='referrer' content='no-referrer'><img "
       "referrerpolicy='origin' src='bla.gif'/>",
       "bla.gif", "http://example.test/", ResourceType::kImage, 0,
       network::mojom::ReferrerPolicy::kOrigin, nullptr},
      // The scanner's state is not reset between test cases, so all subsequent
      // test cases have a document referrer policy of no-referrer.
      {"http://example.test",
       "<link rel=preload as=image referrerpolicy='not-a-valid-policy' "
       "href='bla.gif'/>",
       "bla.gif", "http://example.test/", ResourceType::kImage, 0,
       network::mojom::ReferrerPolicy::kNever, nullptr},
      {"http://example.test",
       "<img referrerpolicy='not-a-valid-policy' src='bla.gif'/>", "bla.gif",
       "http://example.test/", ResourceType::kImage, 0,
       network::mojom::ReferrerPolicy::kNever, nullptr},
      {"http://example.test", "<img src='bla.gif'/>", "bla.gif",
       "http://example.test/", ResourceType::kImage, 0,
       network::mojom::ReferrerPolicy::kNever, nullptr}};

  for (const auto& test_case : test_cases)
    Test(test_case);
}

TEST_F(HTMLPreloadScannerTest, testCors) {
  CorsTestCase test_cases[] = {
      {"http://example.test", "<script src='/script'></script>",
       network::mojom::RequestMode::kNoCors,
       network::mojom::CredentialsMode::kInclude},
      {"http://example.test", "<script crossorigin src='/script'></script>",
       network::mojom::RequestMode::kCors,
       network::mojom::CredentialsMode::kSameOrigin},
      {"http://example.test",
       "<script crossorigin=use-credentials src='/script'></script>",
       network::mojom::RequestMode::kCors,
       network::mojom::CredentialsMode::kInclude},
      {"http://example.test", "<script type='module' src='/script'></script>",
       network::mojom::RequestMode::kCors,
       network::mojom::CredentialsMode::kSameOrigin},
      {"http://example.test",
       "<script type='module' crossorigin='anonymous' src='/script'></script>",
       network::mojom::RequestMode::kCors,
       network::mojom::CredentialsMode::kSameOrigin},
      {"http://example.test",
       "<script type='module' crossorigin='use-credentials' "
       "src='/script'></script>",
       network::mojom::RequestMode::kCors,
       network::mojom::CredentialsMode::kInclude},
  };

  for (const auto& test_case : test_cases) {
    SCOPED_TRACE(test_case.input_html);
    Test(test_case);
  }
}

TEST_F(HTMLPreloadScannerTest, testCSP) {
  CSPTestCase test_cases[] = {
      {"http://example.test",
       "<meta http-equiv=\"Content-Security-Policy\" content=\"default-src "
       "https:\">",
       true},
      {"http://example.test",
       "<meta name=\"viewport\" content=\"width=device-width\">", false},
      {"http://example.test", "<img src=\"example.gif\">", false}};

  for (const auto& test_case : test_cases) {
    SCOPED_TRACE(test_case.input_html);
    Test(test_case);
  }
}

TEST_F(HTMLPreloadScannerTest, BaseURICSPEnforcement) {
  // Regression test for crbug.com/502354038.
  KURL document_url("http://whatever.test/");
  NavigateTo(document_url);

  // Set up the document with a CSP that restricts base-uri to 'none'.
  GetDocument().GetExecutionContext()->GetContentSecurityPolicy()->AddPolicies(
      ParseContentSecurityPolicies(
          "base-uri 'none'",
          network::mojom::blink::ContentSecurityPolicyType::kEnforce,
          network::mojom::blink::ContentSecurityPolicySource::kHTTP,
          document_url));

  // Create the scanner manually after setting up the CSP.
  HTMLParserOptions options(&GetDocument());
  scanner_ = std::make_unique<HTMLPreloadScanner>(
      std::make_unique<HTMLTokenizer>(options), document_url,
      std::make_unique<CachedDocumentParameters>(&GetDocument()),
      CreateMediaValuesData(), TokenPreloadScanner::ScannerType::kMainDocument,
      /* script_token_scanner=*/nullptr,
      /* take_preload=*/HTMLPreloadScanner::TakePreloadFn(),
      Vector<ElementLocator>());

  HTMLMockHTMLResourcePreloader preloader(GetDocument().Url());

  // HTML with a cross-origin <base> tag and a relative image.
  // The <base> tag should be blocked by CSP, so the image should be resolved
  // against the document URL, not the blocked base URL.
  scanner_->AppendToEnd(
      String("<base href='http://attacker.test/'><img src='test.png'>"));

  std::unique_ptr<PendingPreloadData> preload_data = scanner_->Scan(KURL());
  preloader.TakePreloadData(std::move(preload_data));

  // EXPECTATION: The base URL used for the preload request should be the
  // original document base URL, NOT the attacker-controlled one from the <base>
  // tag, because 'http://attacker.test/' violates 'base-uri 'none''.
  preloader.PreloadRequestVerification(ResourceType::kImage, "test.png",
                                       nullptr, 0, ClientHintsPreferences());
}

TEST_F(HTMLPreloadScannerTest, testNonce) {
  NonceTestCase test_cases[] = {
      {"http://example.test", "<script src='/script'></script>", ""},
      {"http://example.test", "<script src='/script' nonce=''></script>", ""},
      {"http://example.test", "<script src='/script' nonce='abc'></script>",
       "abc"},
      {"http://example.test", "<link rel='stylesheet' href='/style'>", ""},
      {"http://example.test", "<link rel='stylesheet' href='/style' nonce=''>",
       ""},
      {"http://example.test",
       "<link rel='stylesheet' href='/style' nonce='abc'>", "abc"},

      // <img> doesn't support nonces:
      {"http://example.test", "<img src='/image'>", ""},
      {"http://example.test", "<img src='/image' nonce=''>", ""},
      {"http://example.test", "<img src='/image' nonce='abc'>", ""},
  };

  for (const auto& test_case : test_cases) {
    SCOPED_TRACE(test_case.input_html);
    Test(test_case);
  }
}

TEST_F(HTMLPreloadScannerTest, testNonceDanglingMarkup) {
  NonceTestCase test_cases[] = {
      // Dangling markup in attribute value should strip nonce.
      {"http://example.test",
       "<script src='/script' nonce='abc' foo='x<script'></script>", ""},
      {"http://example.test",
       "<script src='/script' nonce='abc' foo='x<style'></script>", ""},
      {"http://example.test",
       "<script src='/script' nonce='abc' foo='x<link'></script>", ""},
      // Dangling markup in attribute name should strip nonce.
      {"http://example.test",
       "<script src='/script' nonce='abc' x<script='foo'></script>", ""},
      // Duplicate attributes should strip nonce.
      {"http://example.test",
       "<script src='/script' nonce='abc' foo='a' foo='b'></script>", ""},
      // Normal case: nonce preserved when no dangling markup signals.
      {"http://example.test", "<script src='/script' nonce='abc'></script>",
       "abc"},
      // Link with dangling markup should also be stripped.
      {"http://example.test",
       "<link rel='stylesheet' href='/style' nonce='abc' bar='<link'>", ""},
  };

  for (const auto& test_case : test_cases) {
    SCOPED_TRACE(test_case.input_html);
    Test(test_case);
  }
}

// Tests that a document-level referrer policy (e.g. one set by HTTP header) is
// applied for preload requests.
TEST_F(HTMLPreloadScannerTest, testReferrerPolicyOnDocument) {
  RunSetUp(kViewportEnabled, kPreloadEnabled,
           network::mojom::ReferrerPolicy::kOrigin);
  ReferrerPolicyTestCase test_cases[] = {
      {"http://example.test", "<img src='blah.gif'/>", "blah.gif",
       "http://example.test/", ResourceType::kImage, 0,
       network::mojom::ReferrerPolicy::kOrigin, nullptr},
      {"http://example.test", "<style>@import url('blah.css');</style>",
       "blah.css", "http://example.test/", ResourceType::kCSSStyleSheet, 0,
       network::mojom::ReferrerPolicy::kOrigin, nullptr},
      // Tests that a meta-delivered referrer policy with an unrecognized policy
      // value does not override the document's referrer policy.
      {"http://example.test",
       "<meta name='referrer' content='not-a-valid-policy'><img "
       "src='bla.gif'/>",
       "bla.gif", "http://example.test/", ResourceType::kImage, 0,
       network::mojom::ReferrerPolicy::kOrigin, nullptr},
      // Tests that a meta-delivered referrer policy with a valid policy value
      // does override the document's referrer policy.
      {"http://example.test",
       "<meta name='referrer' content='unsafe-url'><img src='bla.gif'/>",
       "bla.gif", "http://example.test/", ResourceType::kImage, 0,
       network::mojom::ReferrerPolicy::kAlways, nullptr},
  };

  for (const auto& test_case : test_cases)
    Test(test_case);
}

TEST_F(HTMLPreloadScannerTest, testLinkRelPreload) {
  PreloadScannerTestCase test_cases[] = {
      {"http://example.test", "<link rel=preload as=fetch href=bla>", "bla",
       "http://example.test/", ResourceType::kRaw, 0},
      {"http://example.test", "<link rel=preload href=bla as=script>", "bla",
       "http://example.test/", ResourceType::kScript, 0},
      {"http://example.test",
       "<link rel=preload href=bla as=script type='script/foo'>", "bla",
       "http://example.test/", ResourceType::kScript, 0},
      {"http://example.test", "<link rel=preload href=bla as=style>", "bla",
       "http://example.test/", ResourceType::kCSSStyleSheet, 0},
      {"http://example.test",
       "<link rel=preload href=bla as=style type='text/css'>", "bla",
       "http://example.test/", ResourceType::kCSSStyleSheet, 0},
      {"http://example.test",
       "<link rel=preload href=bla as=style type='text/bla'>", nullptr,
       "http://example.test/", ResourceType::kCSSStyleSheet, 0},
      {"http://example.test", "<link rel=preload href=bla as=image>", "bla",
       "http://example.test/", ResourceType::kImage, 0},
      {"http://example.test",
       "<link rel=preload href=bla as=image type='image/webp'>", "bla",
       "http://example.test/", ResourceType::kImage, 0},
      {"http://example.test",
       "<link rel=preload href=bla as=image type='image/bla'>", nullptr,
       "http://example.test/", ResourceType::kImage, 0},
      {"http://example.test", "<link rel=preload href=bla as=font>", "bla",
       "http://example.test/", ResourceType::kFont, 0},
      {"http://example.test",
       "<link rel=preload href=bla as=font type='font/woff2'>", "bla",
       "http://example.test/", ResourceType::kFont, 0},
      {"http://example.test",
       "<link rel=preload href=bla as=font type='font/bla'>", nullptr,
       "http://example.test/", ResourceType::kFont, 0},
      // Until the preload cache is defined in terms of range requests and media
      // fetches we can't reliably preload audio/video content and expect it to
      // be served from the cache correctly. Until
      // https://github.com/w3c/preload/issues/97 is resolved and implemented we
      // need to disable these preloads.
      {"http://example.test", "<link rel=preload href=bla as=video>", nullptr,
       "http://example.test/", ResourceType::kVideo, 0},
      {"http://example.test", "<link rel=preload href=bla as=track>", "bla",
       "http://example.test/", ResourceType::kTextTrack, 0},
      {"http://example.test",
       "<link rel=preload href=bla as=image media=\"(max-width: 800px)\">",
       "bla", "http://example.test/", ResourceType::kImage, 0},
      {"http://example.test",
       "<link rel=preload href=bla as=image media=\"(max-width: 400px)\">",
       nullptr, "http://example.test/", ResourceType::kImage, 0},
      {"http://example.test", "<link rel=preload href=bla>", nullptr,
       "http://example.test/", ResourceType::kRaw, 0},
  };

  for (const auto& test_case : test_cases)
    Test(test_case);
}

// The preload scanner should follow the same policy that the ScriptLoader does
// with regard to the type and language attribute.
TEST_F(HTMLPreloadScannerTest, testScriptTypeAndLanguage) {
  PreloadScannerTestCase test_cases[] = {
      // Allow empty src and language attributes.
      {"http://example.test", "<script src='test.js'></script>", "test.js",
       "http://example.test/", ResourceType::kScript, 0},
      {"http://example.test",
       "<script type='' language='' src='test.js'></script>", "test.js",
       "http://example.test/", ResourceType::kScript, 0},
      // Allow standard language and type attributes.
      {"http://example.test",
       "<script type='text/javascript' src='test.js'></script>", "test.js",
       "http://example.test/", ResourceType::kScript, 0},
      {"http://example.test",
       "<script type='text/javascript' language='javascript' "
       "src='test.js'></script>",
       "test.js", "http://example.test/", ResourceType::kScript, 0},
      // Allow legacy languages in the "language" attribute with an empty
      // type.
      {"http://example.test",
       "<script language='javascript1.1' src='test.js'></script>", "test.js",
       "http://example.test/", ResourceType::kScript, 0},
      // Do not allow legacy languages in the "type" attribute.
      {"http://example.test",
       "<script type='javascript' src='test.js'></script>", nullptr,
       "http://example.test/", ResourceType::kScript, 0},
      {"http://example.test",
       "<script type='javascript1.7' src='test.js'></script>", nullptr,
       "http://example.test/", ResourceType::kScript, 0},
      // Do not allow invalid types in the "type" attribute.
      {"http://example.test", "<script type='invalid' src='test.js'></script>",
       nullptr, "http://example.test/", ResourceType::kScript, 0},
      {"http://example.test", "<script type='asdf' src='test.js'></script>",
       nullptr, "http://example.test/", ResourceType::kScript, 0},
      // Do not allow invalid languages.
      {"http://example.test",
       "<script language='french' src='test.js'></script>", nullptr,
       "http://example.test/", ResourceType::kScript, 0},
      {"http://example.test",
       "<script language='python' src='test.js'></script>", nullptr,
       "http://example.test/", ResourceType::kScript, 0},
  };

  for (const auto& test_case : test_cases)
    Test(test_case);
}

// Regression test for crbug.com/664744.
TEST_F(HTMLPreloadScannerTest, testUppercaseAsValues) {
  PreloadScannerTestCase test_cases[] = {
      {"http://example.test", "<link rel=preload href=bla as=SCRIPT>", "bla",
       "http://example.test/", ResourceType::kScript, 0},
      {"http://example.test", "<link rel=preload href=bla as=fOnT>", "bla",
       "http://example.test/", ResourceType::kFont, 0},
  };

  for (const auto& test_case : test_cases)
    Test(test_case);
}

TEST_F(HTMLPreloadScannerTest, ReferrerHeader) {
  RunSetUp(kViewportEnabled, kPreloadEnabled,
           network::mojom::ReferrerPolicy::kAlways);

  KURL preload_url("http://example.test/sheet.css");
  // TODO(crbug.com/751425): We should use the mock functionality
  // via |PageTestBase::dummy_page_holder_|.
  url_test_helpers::RegisterMockedURLLoadWithCustomResponse(
      preload_url, "", WrappedResourceResponse(ResourceResponse()));

  ReferrerPolicyTestCase test_case = {
      "http://example.test",
      "<link rel='stylesheet' href='sheet.css' type='text/css'>",
      "sheet.css",
      "http://example.test/",
      ResourceType::kCSSStyleSheet,
      0,
      network::mojom::ReferrerPolicy::kAlways,
      "http://whatever.test/"};
  Test(test_case);
}

TEST_F(HTMLPreloadScannerTest, Integrity) {
  IntegrityTestCase test_cases[] = {
      {0, "<script src=bla.js>"},
      {1,
       "<script src=bla.js "
       "integrity=sha256-qznLcsROx4GACP2dm0UCKCzCG+HiZ1guq6ZZDob/Tng=>"},
      {0, "<script src=bla.js integrity=sha257-XXX>"},
      {2,
       "<script src=bla.js "
       "integrity=sha256-qznLcsROx4GACP2dm0UCKCzCG+HiZ1guq6ZZDob/Tng= "
       "sha256-xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxng=>"},
      {1,
       "<script src=bla.js "
       "integrity=sha256-qznLcsROx4GACP2dm0UCKCzCG+HiZ1guq6ZZDob/Tng= "
       "integrity=sha257-XXXX>"},
      {0,
       "<script src=bla.js integrity=sha257-XXX "
       "integrity=sha256-qznLcsROx4GACP2dm0UCKCzCG+HiZ1guq6ZZDob/Tng=>"},
  };

  for (const auto& test_case : test_cases)
    Test(test_case);
}

class MetaCspNoPreloadsAfterTest : public HTMLPreloadScannerTest,
                                   public ::testing::WithParamInterface<bool> {
 public:
  MetaCspNoPreloadsAfterTest() : scopedAllow(GetParam()) {}

  bool ExpectPreloads() const { return GetParam(); }

 private:
  blink::RuntimeEnabledFeaturesTestHelpers::ScopedAllowPreloadingWithCSPMetaTag
      scopedAllow;
};

INSTANTIATE_TEST_SUITE_P(MetaCspNoPreloadsAfterTests,
                         MetaCspNoPreloadsAfterTest,
                         testing::Bool());

// Regression test for http://crbug.com/898795 where preloads after a
// dynamically inserted meta csp tag are dispatched on subsequent calls to the
// HTMLPreloadScanner, after they had been parsed.
TEST_P(MetaCspNoPreloadsAfterTest, NoPreloadsAfter) {
  PreloadScannerTestCase test_cases[] = {
      {"http://example.test",
       "<meta http-equiv='Content-Security-Policy'><link rel=preload href=bla "
       "as=SCRIPT>",
       ExpectPreloads() ? "bla" : nullptr, "http://example.test/",
       ResourceType::kScript, 0},
      // The buffered text referring to the preload above should be
      // cleared, so make sure it is not preloaded on subsequent calls to
      // Scan.
      {"http://example.test", "", nullptr, "http://example.test/",
       ResourceType::kScript, 0},
  };

  for (const auto& test_case : test_cases) {
    Test(test_case);
  }
}

TEST_F(HTMLPreloadScannerTest, LazyLoadImage) {
  RunSetUp(kViewportEnabled);
  LazyLoadImageTestCase test_cases[] = {
      {"<img src='foo.jpg' loading='auto'>", true},
      {"<img src='foo.jpg' loading='lazy'>", false},
      {"<img src='foo.jpg' loading='eager'>", true},
  };
  for (const auto& test_case : test_cases)
    Test(test_case);
}

TEST_F(HTMLPreloadScannerTest, LazyLoadVideoPoster) {
  ScopedLazyLoadVideoAndAudioForTest scoped_feature(true);
  RunSetUp(kViewportEnabled);
  LazyLoadImageTestCase test_cases[] = {
      {"<video poster='foo.jpg'>", true},
      {"<video poster='foo.jpg' loading='lazy'>", false},
      {"<video poster='foo.jpg' loading='eager'>", true},
      {"<video poster='foo.jpg' loading='auto'>", true},
  };
  for (const auto& test_case : test_cases) {
    Test(test_case);
  }
}

// https://crbug.com/1087854
TEST_F(HTMLPreloadScannerTest, CSSImportWithSemicolonInUrl) {
  PreloadScannerTestCase test_cases[] = {
      {"https://example.test",
       "<style>@import "
       "url(\"https://example2.test/css?foo=a;b&bar=d\");</style>",
       "https://example2.test/css?foo=a;b&bar=d", "https://example.test/",
       ResourceType::kCSSStyleSheet, 0},
      {"https://example.test",
       "<style>@import "
       "url('https://example2.test/css?foo=a;b&bar=d');</style>",
       "https://example2.test/css?foo=a;b&bar=d", "https://example.test/",
       ResourceType::kCSSStyleSheet, 0},
      {"https://example.test",
       "<style>@import "
       "url(https://example2.test/css?foo=a;b&bar=d);</style>",
       "https://example2.test/css?foo=a;b&bar=d", "https://example.test/",
       ResourceType::kCSSStyleSheet, 0},
      {"https://example.test",
       "<style>@import \"https://example2.test/css?foo=a;b&bar=d\";</style>",
       "https://example2.test/css?foo=a;b&bar=d", "https://example.test/",
       ResourceType::kCSSStyleSheet, 0},
      {"https://example.test",
       "<style>@import 'https://example2.test/css?foo=a;b&bar=d';</style>",
       "https://example2.test/css?foo=a;b&bar=d", "https://example.test/",
       ResourceType::kCSSStyleSheet, 0},
  };

  for (const auto& test : test_cases)
    Test(test);
}

// https://crbug.com/1181291
TEST_F(HTMLPreloadScannerTest, TemplateInteractions) {
  PreloadScannerTestCase test_cases[] = {
      {"http://example.test", "<template><img src='bla.gif'></template>",
       nullptr, "http://example.test/", ResourceType::kImage, 0},
      {"http://example.test",
       "<template><template><img src='bla.gif'></template></template>", nullptr,
       "http://example.test/", ResourceType::kImage, 0},
      {"http://example.test",
       "<template><template></template><img src='bla.gif'></template>", nullptr,
       "http://example.test/", ResourceType::kImage, 0},
      {"http://example.test",
       "<template><template></template><script "
       "src='test.js'></script></template>",
       nullptr, "http://example.test/", ResourceType::kScript, 0},
      {"http://example.test",
       "<template><template></template><link rel=preload as=fetch "
       "href=bla></template>",
       nullptr, "http://example.test/", ResourceType::kRaw, 0},
      {"http://example.test",
       "<template><template></template><link rel='stylesheet' href='sheet.css' "
       "type='text/css'></template>",
       nullptr, "http://example.test/", ResourceType::kCSSStyleSheet, 0},
  };
  for (const auto& test : test_cases)
    Test(test);
}

// Regression test for https://crbug.com/1181291
TEST_F(HTMLPreloadScannerTest, JavascriptBaseUrl) {
  PreloadScannerTestCase test_cases[] = {
      {"",
       "<base href='javascript:'><base href='javascript:notallowed'><base "
       "href='http://example.test/'><link rel=preload href=bla as=SCRIPT>",
       "bla", "http://example.test/", ResourceType::kScript, 0},
  };

  for (const auto& test_case : test_cases)
    Test(test_case);
}

TEST_F(HTMLPreloadScannerTest, OtherRulesBeforeImport) {
  PreloadScannerTestCase test_cases[] = {
      {"https://example.test",
       R"HTML(
       <style>
         @charset "utf-8";
         @import url("https://example2.test/lib.css");
       </style>
       )HTML",
       "https://example2.test/lib.css", "https://example.test/",
       ResourceType::kCSSStyleSheet, 0},
      {"https://example.test",
       R"HTML(
       <style>
         @layer foo, bar;
         @import url("https://example2.test/lib.css");
       </style>
       )HTML",
       "https://example2.test/lib.css", "https://example.test/",
       ResourceType::kCSSStyleSheet, 0},
      {"https://example.test",
       R"HTML(
       <style>
         @charset "utf-8";
         @layer foo, bar;
         @import url("https://example2.test/lib.css");
       </style>
       )HTML",
       "https://example2.test/lib.css", "https://example.test/",
       ResourceType::kCSSStyleSheet, 0},
  };

  for (const auto& test : test_cases)
    Test(test);
}

TEST_F(HTMLPreloadScannerTest, PreloadLayeredImport) {
  PreloadScannerTestCase test_cases[] = {
      {"https://example.test",
       R"HTML(
       <style>
         @import url("https://example2.test/lib.css") layer
       </style>
       )HTML",
       "https://example2.test/lib.css", "https://example.test/",
       ResourceType::kCSSStyleSheet, 0},
      {"https://example.test",
       R"HTML(
        <style>
          @import url("https://example2.test/lib.css") layer;
        </style>
        )HTML",
       "https://example2.test/lib.css", "https://example.test/",
       ResourceType::kCSSStyleSheet, 0},
      {"https://example.test",
       R"HTML(
        <style>
          @import url("https://example2.test/lib.css") layer(foo)
        </style>
        )HTML",
       "https://example2.test/lib.css", "https://example.test/",
       ResourceType::kCSSStyleSheet, 0},
      {"https://example.test",
       R"HTML(
        <style>
          @import url("https://example2.test/lib.css") layer(foo);
        </style>
        )HTML",
       "https://example2.test/lib.css", "https://example.test/",
       ResourceType::kCSSStyleSheet, 0},
      {"https://example.test",
       R"HTML(
       <style>
         @layer foo, bar;
         @import url("https://example2.test/lib.css") layer
       </style>
       )HTML",
       "https://example2.test/lib.css", "https://example.test/",
       ResourceType::kCSSStyleSheet, 0},
      {"https://example.test",
       R"HTML(
       <style>
         @layer foo, bar;
         @import url("https://example2.test/lib.css") layer;
       </style>
       )HTML",
       "https://example2.test/lib.css", "https://example.test/",
       ResourceType::kCSSStyleSheet, 0},
      {"https://example.test",
       R"HTML(
       <style>
         @layer foo, bar;
         @import url("https://example2.test/lib.css") layer(foo)
       </style>
       )HTML",
       "https://example2.test/lib.css", "https://example.test/",
       ResourceType::kCSSStyleSheet, 0},
      {"https://example.test",
       R"HTML(
       <style>
         @layer foo, bar;
         @import url("https://example2.test/lib.css") layer(foo);
       </style>
       )HTML",
       "https://example2.test/lib.css", "https://example.test/",
       ResourceType::kCSSStyleSheet, 0},
      {"https://example.test",
       R"HTML(
        <style>
          @import url("https://example2.test/lib.css") layer foo;
        </style>
        )HTML",
       nullptr},
      {"https://example.test",
       R"HTML(
        <style>
          @import url("https://example2.test/lib.css") layer(foo) bar;
        </style>
        )HTML",
       nullptr},
      {"https://example.test",
       R"HTML(
        <style>
          @import url("https://example2.test/lib.css") layer();
        </style>
        )HTML",
       nullptr},
  };

  for (const auto& test : test_cases)
    Test(test);
}

TEST_F(HTMLPreloadScannerTest, TokenStreamMatcher) {
  ElementLocator locator;
  auto* c = locator.add_components()->mutable_id();
  c->set_id_attr("target");

  TokenStreamMatcherTestCase test_case = {locator,
                                          R"HTML(
    <div>
      <img src="not-interesting.jpg">
      <img src="super-interesting.jpg" id="target">
      <img src="not-interesting2.jpg">
    </div>
    )HTML",
                                          "super-interesting.jpg", true};
  Test(test_case);
}


class HTMLPreloadScannerDataUrlsTest
    : public HTMLPreloadScannerTest,
      public testing::WithParamInterface<bool> {
 public:
  HTMLPreloadScannerDataUrlsTest() = default;

 protected:
  bool IsPreloadLinkRelDataUrlsEnabled() { return GetParam(); }
};

INSTANTIATE_TEST_SUITE_P(HTMLPreloadScannerDataUrlsTest,
                         HTMLPreloadScannerDataUrlsTest,
                         testing::Bool());

TEST_P(HTMLPreloadScannerDataUrlsTest, testDataUrls) {
  ScopedPreloadLinkRelDataUrlsForTest preload_link_rel_data_urls(
      IsPreloadLinkRelDataUrlsEnabled());
  PreloadScannerTestCase test_cases[] = {
      {"http://example.test",
       "<link rel=preload href='data:text/html,<p>data</data>'>", nullptr,
       "http://example.test/", ResourceType::kRaw, 0},
      {"http://example.test",
       "<link rel=preload as=style "
       "href='data:text/css;charset=UTF-8,*%7Bcolor%3Ablue%3B%7D'>",
       IsPreloadLinkRelDataUrlsEnabled()
           ? "data:text/css;charset=UTF-8,*%7Bcolor%3Ablue%3B%7D"
           : nullptr,
       "http://example.test/", ResourceType::kCSSStyleSheet, 0},
      {"http://example.test", "<img src='data:text/html,<p>data</data>'>",
       nullptr, "http://example.test/", ResourceType::kImage, 0},
      {"data:text/html,<a>anchor</a>", "<img src='#anchor'>", nullptr,
       "http://example.test/", ResourceType::kImage, 0},
      {"http://example.test",
       "<link rel=preload as=image "
       "href='data:image/"
       "png;base64,"
       "iVBORw0KGgoAAAANSUhEUgAAAAIAAAACCAYAAABytg0kAAAAFElEQVQYlWNk+M/"
       "wn4GBgYGJAQoAHhgCAh6X4CYAAAAASUVORK5CYII='>",
       IsPreloadLinkRelDataUrlsEnabled()
           ? "data:image/"
             "png;base64,"
             "iVBORw0KGgoAAAANSUhEUgAAAAIAAAACCAYAAABytg0kAAAAFElEQVQYlWNk+M/"
             "wn4GBgYGJAQoAHhgCAh6X4CYAAAAASUVORK5CYII="
           : nullptr,
       "http://example.test/", ResourceType::kImage, 0},
  };

  for (const auto& test_case : test_cases) {
    HTMLPreloadScannerTest::Test(test_case);
  }
}

enum class LcppPreloadLazyLoadImageType {
  kNativeLazyLoad,
  kCustomLazyLoad,
  kAll,
};

class HTMLPreloadScannerLCPPLazyLoadImageTest
    : public HTMLPreloadScannerTest,
      public testing::WithParamInterface<LcppPreloadLazyLoadImageType> {
 public:
  HTMLPreloadScannerLCPPLazyLoadImageTest() {
    switch (GetParam()) {
      case LcppPreloadLazyLoadImageType::kNativeLazyLoad:
        scoped_feature_list_.InitAndEnableFeatureWithParameters(
            blink::features::kLCPPLazyLoadImagePreload,
            {{blink::features::kLCPCriticalPathPredictorPreloadLazyLoadImageType
                  .name,
              "native_lazy_loading"}});
        break;
      case LcppPreloadLazyLoadImageType::kCustomLazyLoad:
        scoped_feature_list_.InitAndEnableFeatureWithParameters(
            blink::features::kLCPPLazyLoadImagePreload,
            {{blink::features::kLCPCriticalPathPredictorPreloadLazyLoadImageType
                  .name,
              "custom_lazy_loading"}});
        break;
      case LcppPreloadLazyLoadImageType::kAll:
        scoped_feature_list_.InitAndEnableFeatureWithParameters(
            blink::features::kLCPPLazyLoadImagePreload,
            {{blink::features::kLCPCriticalPathPredictorPreloadLazyLoadImageType
                  .name,
              "all"}});
        break;
    }
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

INSTANTIATE_TEST_SUITE_P(
    All,
    HTMLPreloadScannerLCPPLazyLoadImageTest,
    ::testing::Values(LcppPreloadLazyLoadImageType::kNativeLazyLoad,
                      LcppPreloadLazyLoadImageType::kCustomLazyLoad,
                      LcppPreloadLazyLoadImageType::kAll));

TEST_P(HTMLPreloadScannerLCPPLazyLoadImageTest,
       TokenStreamMatcherWithLoadingLazy) {
  ElementLocator locator;
  auto* c = locator.add_components()->mutable_id();
  c->set_id_attr("target");

  switch (GetParam()) {
    case LcppPreloadLazyLoadImageType::kNativeLazyLoad:
      CachedDocumentParameters::SetLcppPreloadLazyLoadImageTypeForTesting(
          features::LcppPreloadLazyLoadImageType::kNativeLazyLoading);
      Test(TokenStreamMatcherTestCase{locator, R"HTML(
        <div>
          <img src="not-interesting.jpg">
          <img src="super-interesting.jpg" id="target" loading="lazy">
          <img src="not-interesting2.jpg">
        </div>
        )HTML",
                                      "super-interesting.jpg", true});
      break;
    case LcppPreloadLazyLoadImageType::kCustomLazyLoad:
      CachedDocumentParameters::SetLcppPreloadLazyLoadImageTypeForTesting(
          features::LcppPreloadLazyLoadImageType::kCustomLazyLoading);
      Test(TokenStreamMatcherTestCase{locator, R"HTML(
        <div>
          <img src="not-interesting.jpg">
          <img data-src="super-interesting.jpg" id="target">
          <img src="not-interesting2.jpg">
        </div>
        )HTML",
                                      "super-interesting.jpg", true});
      break;
    case LcppPreloadLazyLoadImageType::kAll:
      CachedDocumentParameters::SetLcppPreloadLazyLoadImageTypeForTesting(
          features::LcppPreloadLazyLoadImageType::kAll);
      Test(TokenStreamMatcherTestCase{locator, R"HTML(
        <div>
          <img src="not-interesting.jpg">
          <img src="super-interesting.jpg" id="target" loading="lazy">
          <img src="not-interesting2.jpg">
        </div>
        )HTML",
                                      "super-interesting.jpg", true});
      Test(TokenStreamMatcherTestCase{locator, R"HTML(
        <div>
          <img src="not-interesting.jpg">
          <img data-src="super-interesting.jpg" id="target">
          <img src="not-interesting2.jpg">
        </div>
        )HTML",
                                      "super-interesting.jpg", true});
      break;
  }

  CachedDocumentParameters::SetLcppPreloadLazyLoadImageTypeForTesting(
      std::nullopt);
}

TEST_P(HTMLPreloadScannerLCPPLazyLoadImageTest,
       TokenStreamMatcherWithLoadingLazyAutoSizes) {
  ElementLocator locator;
  auto* c = locator.add_components()->mutable_id();
  c->set_id_attr("target");

  switch (GetParam()) {
    case LcppPreloadLazyLoadImageType::kNativeLazyLoad:
    case LcppPreloadLazyLoadImageType::kCustomLazyLoad:
    case LcppPreloadLazyLoadImageType::kAll:
      Test(TokenStreamMatcherTestCase{locator, R"HTML(
        <div>
          <img src="not-interesting.jpg">
          <img src="super-interesting.jpg" id="target" loading="lazy" sizes="auto">
          <img src="not-interesting2.jpg">
        </div>
        )HTML",
                                      nullptr, false});
      break;
  }
}

class HTMLPreloadScannerSkipInertMarkupTest : public HTMLPreloadScannerTest {
 protected:
  enum class FastSkipMode { kDisabled, kEnabled };
  enum class SimdScanMode { kDisabled, kEnabled };
  enum class LineNumberMode { kInclude, kExclude };

  struct ScanSnapshot {
    struct RequestSummary {
      String url;
      String base_url;
      ResourceType resource_type;
      RenderBlockingBehavior render_blocking_behavior;
      TextPosition position;
      bool is_potentially_lcp = false;

      friend bool operator==(const RequestSummary&,
                             const RequestSummary&) = default;
    };

    struct MetaCHSummary {
      String value;
      network::MetaCHType type;
      bool is_doc_preloader = false;

      friend bool operator==(const MetaCHSummary&,
                             const MetaCHSummary&) = default;
    };

    Vector<RequestSummary> requests;
    Vector<MetaCHSummary> meta_ch_values;
    std::optional<ViewportDescription> viewport;
    int csp_meta_tag_count = 0;
    bool has_located_potential_lcp_element = false;

    friend bool operator==(const ScanSnapshot&, const ScanSnapshot&) = default;
  };

  ScanSnapshot RunScan(
      FastSkipMode fast_skip_mode,
      SimdScanMode simd_scan_mode,
      const Vector<String>& chunks,
      LineNumberMode line_number_mode = LineNumberMode::kInclude,
      Vector<ElementLocator> locators = {}) {
    base::test::ScopedFeatureList simd_feature;
    simd_feature.InitWithFeatureState(features::kHTMLTokenizerSimdScan,
                                      simd_scan_mode == SimdScanMode::kEnabled);
    ScopedHTMLPreloadScannerSkipInertMarkupForTest scoped_feature(
        fast_skip_mode == FastSkipMode::kEnabled);
    RunSetUp(kViewportEnabled, kPreloadEnabled,
             network::mojom::ReferrerPolicy::kDefault,
             /*use_secure_document_url=*/false, std::move(locators));

    ScanSnapshot snapshot;
    const KURL base_url("http://example.test/");
    for (const String& chunk : chunks) {
      SegmentedString segmented(chunk);
      if (line_number_mode == LineNumberMode::kExclude) {
        segmented.SetExcludeLineNumbers();
      }
      scanner_->AppendToEnd(segmented);
      std::unique_ptr<PendingPreloadData> data = scanner_->Scan(base_url);
      snapshot.csp_meta_tag_count += data->csp_meta_tag_count;
      snapshot.has_located_potential_lcp_element |=
          data->has_located_potential_lcp_element;
      if (data->viewport.has_value()) {
        snapshot.viewport = data->viewport;
      }
      for (const MetaCHValue& meta_ch : data->meta_ch_values) {
        snapshot.meta_ch_values.push_back(ScanSnapshot::MetaCHSummary{
            .value = meta_ch.value,
            .type = meta_ch.type,
            .is_doc_preloader = meta_ch.is_doc_preloader,
        });
      }
      snapshot.requests.reserve(snapshot.requests.size() +
                                data->requests.size());
      for (const std::unique_ptr<PreloadRequest>& request : data->requests) {
        snapshot.requests.push_back(ScanSnapshot::RequestSummary{
            .url = request->ResourceURL(),
            .base_url = request->BaseURL().GetString(),
            .resource_type = request->GetResourceType(),
            .render_blocking_behavior = request->GetRenderBlockingBehavior(),
            .position = request->InitiatorPositionForTestingOnly(),
            .is_potentially_lcp = request->IsPotentiallyLCPElement(),
        });
      }
    }
    return snapshot;
  }

  void ExpectParity(const Vector<String>& chunks,
                    wtf_size_t expected_request_count,
                    LineNumberMode line_number_mode = LineNumberMode::kInclude,
                    Vector<ElementLocator> locators = {}) {
    const ScanSnapshot baseline =
        RunScan(FastSkipMode::kDisabled, SimdScanMode::kDisabled, chunks,
                line_number_mode, locators);

    EXPECT_EQ(baseline.requests.size(), expected_request_count);
    for (const SimdScanMode simd_mode :
         {SimdScanMode::kDisabled, SimdScanMode::kEnabled}) {
      EXPECT_EQ(RunScan(FastSkipMode::kEnabled, simd_mode, chunks,
                        line_number_mode, locators),
                baseline);
    }
  }
};

TEST_F(HTMLPreloadScannerSkipInertMarkupTest,
       SkipInertMarkupAdvancesPastInertMarkupAndStopsAtBoundaries) {
  ScopedHTMLPreloadScannerSkipInertMarkupForTest enabled(true);
  RunSetUp(kViewportEnabled);
  scanner_->AppendToEnd(SegmentedString(
      "<div>hello<blockquote class=\"a>b\" disabled>x</blockquote></div>"
      "<img src='a.png'>"));
  EXPECT_EQ(scanner_->SkipInertMarkupForTesting(), "<img src='a.png'>");

  RunSetUp(kViewportEnabled);
  scanner_->AppendToEnd(SegmentedString("<div>a<!-- comment --><img src='a'>"));
  EXPECT_EQ(scanner_->SkipInertMarkupForTesting(),
            "<!-- comment --><img src='a'>");

  RunSetUp(kViewportEnabled);
  scanner_->AppendToEnd(SegmentedString("<div>trailing cr\r"));
  EXPECT_EQ(scanner_->SkipInertMarkupForTesting(), "\r");

  RunSetUp(kViewportEnabled);
  SegmentedString excluded("<div>ignored</div><img src='a.png'>");
  excluded.SetExcludeLineNumbers();
  scanner_->AppendToEnd(excluded);
  EXPECT_EQ(scanner_->SkipInertMarkupForTesting(),
            "<div>ignored</div><img src='a.png'>");

  ElementLocator locator;
  locator.add_components()->mutable_id()->set_id_attr("hero");
  RunSetUp(kViewportEnabled, kPreloadEnabled,
           network::mojom::ReferrerPolicy::kDefault,
           /*use_secure_document_url=*/false, {locator});
  scanner_->AppendToEnd(SegmentedString("<div>lcp</div><img src='a.png'>"));
  EXPECT_EQ(scanner_->SkipInertMarkupForTesting(),
            "<div>lcp</div><img src='a.png'>");

  RunSetUp(kViewportEnabled);
  scanner_->AppendToEnd(SegmentedString("<template>"));
  scanner_->Scan(KURL("http://example.test/"));
  scanner_->AppendToEnd(
      SegmentedString("<div>inside template</div></template>"));
  EXPECT_EQ(scanner_->SkipInertMarkupForTesting(), "</template>");

  RunSetUp(kViewportEnabled);
  scanner_->AppendToEnd(SegmentedString("<template shadowrootmode='open'>"));
  scanner_->Scan(KURL("http://example.test/"));
  scanner_->AppendToEnd(
      SegmentedString("<div>inside dsd</div><img src='dsd.png'></template>"));
  EXPECT_EQ(scanner_->SkipInertMarkupForTesting(),
            "<img src='dsd.png'></template>");

  ScopedHTMLPreloadScannerSkipInertMarkupForTest disabled(false);
  RunSetUp(kViewportEnabled);
  scanner_->AppendToEnd(SegmentedString("<div>off</div><img src='a.png'>"));
  EXPECT_EQ(scanner_->SkipInertMarkupForTesting(),
            "<div>off</div><img src='a.png'>");
}

TEST_F(HTMLPreloadScannerSkipInertMarkupTest,
       InertMarkupCommentsAndAttributesParity) {
  static constexpr char kChunkWithNulls[] =
      "<div>text\0with\0nulls</div>"
      "<div data-z=\"ok\0val\" a=\"1\"b=\"2\" a/=\"1\">"
      "<?pi target?><<img src='after_lt.png'>"
      "<blockquote>long tag</div >";
  const String chunk_with_nulls = String::FromUtf8(
      std::string_view(kChunkWithNulls, sizeof(kChunkWithNulls) - 1));
  const Vector<String> chunks = {
      R"HTML(<!doctype html><html><head><meta name='viewport' content='width=device-width'><meta http-equiv='Accept-CH' content='DPR'><!-- ordinary comment with <img src='ignored.png'> --><!--> <!---> <!-- weird --!><div class="a>b" data-x='c<d' disabled a=1/2 b=>1 < 2</div><a href=https://example.test/page>link</a><span/><section data-split="part1)HTML",
      R"HTML(part2" data-ok="1">text</section></head><body><p>paragraph</p><link rel='stylesheet' href='site.css'><IMG SRC='hero.png'>)HTML",
      chunk_with_nulls,
      R"HTML(<meta http-equiv='Content-Security-Policy' content="default-src 'self'"></body></html>)HTML"};

  ExpectParity(chunks, /*expected_request_count=*/3u);
}

TEST_F(HTMLPreloadScannerSkipInertMarkupTest,
       RawTextRCDATAAndPlaintextTransitionsParity) {
  const Vector<String> chunks = {
      "<div><script>var a = '<img src=fake.png>';</scr",
      "ipt><style>/* c */ @import url('imported.css'); .b{}</style>"
      "<title><img src='nope1.png'></title>"
      "<textarea><img src='nope2.png'></textarea>"
      "<iframe><img src='nope3.png'></iframe>"
      "<xmp><img src='nope4.png'></xmp>"
      "<noembed><img src='nope5.png'></noembed>"
      "<noframes><img src='nope6.png'></noframes>"
      "<noscript><img src='nope7.png'></noscript>"
      "<img src='real.png'><plaintext><img src='nope8.png'>"};

  GetDocument().GetSettings()->SetScriptEnabled(true);
  ExpectParity(chunks, /*expected_request_count=*/2u);
  GetDocument().GetSettings()->SetScriptEnabled(false);
  ExpectParity(chunks, /*expected_request_count=*/3u);
}

TEST_F(HTMLPreloadScannerSkipInertMarkupTest,
       LineAndColumnFidelityAcrossCRLFAnd16BitStrings) {
  const auto utf16_chunk = String::FromUtf8(
      "<div>héllo\nworld\r\nbare\rcr\r\n"
      "<!-- 日本語\ncomment -->\r");
  const auto second_chunk =
      String::FromUtf8("\n<p>après</p><img src='utf16.png'>");

  EXPECT_FALSE(utf16_chunk.Is8Bit());
  ExpectParity({utf16_chunk, second_chunk}, /*expected_request_count=*/1u);
  ExpectParity({utf16_chunk, second_chunk}, /*expected_request_count=*/1u,
               LineNumberMode::kExclude);
}

TEST_F(HTMLPreloadScannerSkipInertMarkupTest,
       SpecialContextsAndLCPLocatorsParity) {
  ElementLocator locator;
  locator.add_components()->mutable_id()->set_id_attr("hero");
  const Vector<String> chunks = {
      R"HTML(<div><template><img src='inert_tpl.png'></template><template shadowrootmode='open'><img src='dsd.png'></template><svg><image href='svg.png'></image></svg><math><script src='ignored_math.js'></script></math><picture><source srcset='pic.webp'><img src='fallback.png'></picture><script type='webbundle'>{"source":"b.wbn","resources":["http://example.test/bundled.js"]}</script><script src='bundled.js'></script><img id='hero' src='hero.png'></div>)HTML"};

  ExpectParity(chunks, /*expected_request_count=*/4u);
  ExpectParity(chunks, /*expected_request_count=*/4u, LineNumberMode::kInclude,
               {locator});
}

}  // namespace blink
