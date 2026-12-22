// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_PROTO_WRAPPERS_PAGE_CONTEXT_EXTRACTOR_JAVA_SCRIPT_FEATURE_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_PROTO_WRAPPERS_PAGE_CONTEXT_EXTRACTOR_JAVA_SCRIPT_FEATURE_H_

#import <optional>
#import <string>
#import <vector>

#import "base/no_destructor.h"
#import "ios/public/provider/chrome/browser/intelligence/proto_wrappers/page_context_wrapper_api.h"
#import "ios/web/public/js_messaging/java_script_feature.h"

class GURL;

namespace base {
class DictValue;
}  // namespace base

namespace web {
class WebFrame;
}  // namespace web

// Javascript feature extracting context from the page content of a frame.
// This gives back the context in a format that can be ingested by the
// PageContextWrapper to get a optimization_guide::proto::PageContext for the
// page content.
class PageContextExtractorJavaScriptFeature : public web::JavaScriptFeature {
 public:
  // Result of `CheckShouldDetach()` containing the boolean detach signal and
  // any provider-requested `<meta>` tags extracted from the frame tree.
  struct DetachCheckResult {
    DetachCheckResult();
    DetachCheckResult(const DetachCheckResult&);
    DetachCheckResult& operator=(const DetachCheckResult&);
    DetachCheckResult(DetachCheckResult&&) noexcept;
    DetachCheckResult& operator=(DetachCheckResult&&) noexcept;
    ~DetachCheckResult();

    // True if the JS detach check requested detaching the PageContext.
    bool should_detach = false;
    // Provider-requested `<meta>` tags extracted from the frame tree; left
    // empty when `should_detach` is true.
    std::vector<ios::provider::PageContextMetaTag> meta_tags;
  };

  static PageContextExtractorJavaScriptFeature* GetInstance();

  // Returns `frame->GetUrl()` for HTTP(S) frames, falling back to the frame's
  // security origin URL for inherited-origin frames (e.g. `about:blank`,
  // `about:srcdoc`, `blob:`).
  static GURL GetEligibilityUrlForFrame(const web::WebFrame* frame);

  // Parses any provider-requested eligibility `<meta>` tags from `dict`
  // returned by `pageContextExtractor.extractPageContext` or
  // `pageContextExtractor.checkShouldDetach`.
  static std::vector<ios::provider::PageContextMetaTag>
  ParseEligibilityMetaTags(const base::DictValue& dict);

  // Extracts the page context from the `frame` content. Calls `callback` when
  // done with the page context represented by a base::Value object or
  // `std::nullopt` if the `timeout` is reached when waiting on the results from
  // the JS call. Supply a unique `nonce` token to prevent double extracting the
  // content from frames during a given round of page context extraction (see
  // PageContextWrapper for more details).
  //
  // Does the context extraction recursively by traversing same-origin nested
  // iframes to retrieve their context as well, constructing a tree
  // structure that follows the iframe hierarchy. Excludes xorigin iframes.
  // iframes are marked as processed with the `nonce` via a DOM attribute to
  // avoid double extraction. Stops extraction (leaving it in a partial state)
  // if the PageContext should be detached, or the frame is not the top-most
  // same-origin frame.
  //
  // The extraction results returned via the `callback` can be in 3 formats
  // depending on the extraction outcome: `FrameData` if the context could be
  // extracted, `DetachData` if it was detached, or
  // `EligibilityMetaTagsOnlyData` when content extraction is skipped on an
  // eligibility-gated frame (e.g., non-top-most same-origin or body-less
  // frame); see `resources/page_context_extractor.ts` for more details.
  // Expects the JavaScript to return a serialized JSON string of the page
  // context (which is parsed into an optional `base::Value`), or a native dict
  // from WebKit serialization for `DetachData` or
  // `EligibilityMetaTagsOnlyData`.
  void ExtractPageContext(
      web::WebFrame* frame,
      bool include_cross_origin_frame_content,
      bool use_rich_extraction,
      bool use_rich_extraction_with_actionable,
      bool extract_paid_content,
      bool attempt_paid_content_json_fixing,
      bool include_sensitive_payments_for_redaction,
      bool extract_autofill_otp_redactions,
      bool extract_password_screenshot_redactions,
      const std::string& nonce,
      base::TimeDelta timeout,
      base::OnceCallback<void(std::optional<base::Value>)> callback);

  // Evaluates whether the page context should be detached for `frame` or any
  // same-origin subframe reachable from its DOM (including open Shadow DOM),
  // and collects any provider-requested `<meta>` tags for native eligibility
  // checks. Calls `callback` with the result, or `std::nullopt` if `frame` is
  // null, the JS call cannot be executed, returns an unexpected value, or
  // times out.
  void CheckShouldDetach(
      web::WebFrame* frame,
      base::TimeDelta timeout,
      base::OnceCallback<void(std::optional<DetachCheckResult>)> callback);

 private:
  friend class base::NoDestructor<PageContextExtractorJavaScriptFeature>;

  PageContextExtractorJavaScriptFeature();
  ~PageContextExtractorJavaScriptFeature() override;

  PageContextExtractorJavaScriptFeature(
      const PageContextExtractorJavaScriptFeature&) = delete;
  PageContextExtractorJavaScriptFeature& operator=(
      const PageContextExtractorJavaScriptFeature&) = delete;

  // Returns the placeholder replacements for the feature script.
  FeatureScript::PlaceholderReplacements GetReplacements();
};

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_PROTO_WRAPPERS_PAGE_CONTEXT_EXTRACTOR_JAVA_SCRIPT_FEATURE_H_
