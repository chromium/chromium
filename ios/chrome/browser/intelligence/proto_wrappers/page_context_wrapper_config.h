// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_PROTO_WRAPPERS_PAGE_CONTEXT_WRAPPER_CONFIG_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_PROTO_WRAPPERS_PAGE_CONTEXT_WRAPPER_CONFIG_H_

#import <Foundation/Foundation.h>

#import <optional>
#import <string>

// Configuration for the PageContextWrapper.
class PageContextWrapperConfig {
 public:
  // Policy controlling when a live snapshot is captured vs. retrieved from
  // cache storage (when `shouldGetSnapshot` is YES).
  enum class SnapshotCachePolicy {
    // Captures live when the WebState is visible; uses the cache when hidden.
    kUseCacheWhenHidden,

    // Captures live when the WebState is visible or when the cache is empty;
    // otherwise uses the cache.
    kCaptureWhenVisibleOrUncached,

    // Always captures a live snapshot, bypassing the cache.
    kBypassCache,
  };

  // Image format used to encode the tab screenshot. The encoded bytes are
  // stored in `PageContext.tab_screenshot` for every format, even though that
  // field's proto comment only mentions PNG.
  enum class ScreenshotFormat {
    kPng,
    kJpeg,
  };

  // TODO(crbug.com/581395018): Make PageContextWrapperConfig movable.
  PageContextWrapperConfig(const PageContextWrapperConfig&);
  PageContextWrapperConfig& operator=(const PageContextWrapperConfig&);
  ~PageContextWrapperConfig();

  // True to graft cross-origin frames. When true, the extractor will return
  // remote frame tokens for cross-origin frames instead of skipping them. These
  // tokens are then used to match with the content of the corresponding frames
  // (which content is extracted separately) and graft them into the APC tree,
  // preserving the tree structure.
  bool graft_cross_origin_frame_content() const;

  // True to use the TreeWalker for Page Context extraction (Rich Extraction).
  bool use_rich_extraction() const;

  // True to extract actionable information alongside rich extraction.
  // This needs and will implicitly activate rich extraction.
  bool use_rich_extraction_with_actionable() const;

  // True to extract paid content from the page context.
  // This needs and will implicitly activate rich extraction.
  bool extract_paid_content() const;

  // True to attempt to fix malformed paid content JSON.
  // This needs and will implicitly activate rich extraction.
  bool attempt_paid_content_json_fixing() const;

  // True to include sensitive payments for redaction.
  // This mirrors the `include_sensitive_payments_for_redaction` flag in
  // Blink's `mojom::blink::AIPageContentOptions`.
  bool include_sensitive_payments_for_redaction() const;

  // Returns the variant of the configuration to inject into the histograms.
  // Does not include all config bits, only structure-defining ones
  // ("InnerTextOnly", "Rich", and "RichAndActionable").
  std::string GetApcConfigVariant() const;

  // True to extract autofill metadata.
  bool extract_autofill() const;

  // True to apply redacting metadata for credit card numbers.
  bool extract_autofill_credit_card_redactions() const;

  // True to apply redacting metadata for OTP fields.
  bool extract_autofill_otp_redactions() const;

  // True to apply redacting metadata and geometry for password fields.
  bool extract_password_screenshot_redactions() const;

  // True to block page context extraction on unsafe pages.
  bool block_unsafe_pages() const;

  // Returns whether only same-site iframe data should be extracted.
  bool include_same_site_only() const;

  // Returns the policy controlling when a live snapshot is captured vs.
  // retrieved from cache.
  SnapshotCachePolicy snapshot_cache_policy() const;

  // Returns the image format used to encode the tab screenshot.
  ScreenshotFormat screenshot_format() const;

  // Returns the compression quality (0.0 to 1.0) for the tab screenshot, or
  // nullopt if unset. Only used when `screenshot_format()` is `kJpeg`.
  std::optional<float> screenshot_quality() const;

  // Returns the MIME type matching `screenshot_format()`.
  std::string screenshot_mime_type() const;

  // True to allow HTTP(S) `application/pdf` tabs through the eligibility gate
  // when `shouldGetAnnotatedPageContent` is enabled.
  //
  // PDF APC extraction currently only succeeds on iOS 26+, where `WKWebView`
  // exposes a main `WebFrame` for PDFs.
  //
  // TODO(crbug.com/600174435): Support PDF APC extraction on earlier iOS
  // versions.
  bool allow_pdf_apc() const;

 private:
  friend class PageContextWrapperConfigBuilder;

  // Private constructor forces usage of the Builder.
  explicit PageContextWrapperConfig(
      bool graft_cross_origin_frame_content,
      bool use_rich_extraction,
      bool use_rich_extraction_with_actionable,
      bool extract_paid_content,
      bool attempt_paid_content_json_fixing,
      bool extract_autofill,
      bool extract_autofill_credit_card_redactions,
      bool include_sensitive_payments_for_redaction,
      bool extract_autofill_otp_redactions,
      bool extract_password_screenshot_redactions,
      bool block_unsafe_pages,
      bool include_same_site_only,
      SnapshotCachePolicy snapshot_cache_policy,
      ScreenshotFormat screenshot_format,
      std::optional<float> screenshot_quality,
      bool allow_pdf_apc);

  // Bit to graft cross-origin frames.
  bool graft_cross_origin_frame_content_;

  // Bit to use the TreeWalker (Rich Extraction).
  bool use_rich_extraction_;

  // Bit to use the TreeWalker (Rich Extraction) with actionable Mode.
  bool use_rich_extraction_with_actionable_;

  // Bit to extract paid content.
  bool extract_paid_content_;

  // Bit to attempt to fix malformed paid content JSON.
  bool attempt_paid_content_json_fixing_;

  // Bit to extract autofill metadata.
  bool extract_autofill_;

  // Bit to apply Autofill credit card redaction policies.
  bool extract_autofill_credit_card_redactions_;

  // Bit to include sensitive payments for redaction.
  bool include_sensitive_payments_for_redaction_;

  // Bit to apply Autofill OTP redaction policies.
  bool extract_autofill_otp_redactions_;

  // Bit to apply password screenshot redaction policies.
  bool extract_password_screenshot_redactions_;

  // Bit to block page context extraction on unsafe pages.
  bool block_unsafe_pages_;

  // Bit to extract only same-site iframe data.
  bool include_same_site_only_;

  // Policy controlling when a live snapshot is captured vs. retrieved from
  // cache.
  SnapshotCachePolicy snapshot_cache_policy_;

  // Image format used to encode the tab screenshot.
  ScreenshotFormat screenshot_format_;

  // Compression quality for the tab screenshot.
  std::optional<float> screenshot_quality_;

  // Bit to allow `application/pdf` tabs when extracting APC.
  bool allow_pdf_apc_;
};

// Builder for PageContextWrapperConfig.
class PageContextWrapperConfigBuilder {
 public:
  PageContextWrapperConfigBuilder();
  ~PageContextWrapperConfigBuilder();

  // Sets whether to graft cross-origin frames.
  PageContextWrapperConfigBuilder& SetGraftCrossOriginFrameContent(
      bool graft_cross_origin_frame_content);

  // Sets whether to use the TreeWalker (Rich Extraction).
  PageContextWrapperConfigBuilder& SetUseRichExtraction(
      bool use_rich_extraction);

  // Shorthand to configure rich extraction (APC V2) defaults for iOS features.
  // Sets use_rich_extraction, graft_cross_origin_frame_content, and
  // extract_paid_content.
  PageContextWrapperConfigBuilder& SetDefaultRichExtraction(
      bool use_rich_extraction);

  // Sets whether to extract actionable information alongside rich extraction.
  // This needs and will implicitly activate rich extraction.
  PageContextWrapperConfigBuilder& SetUseRichExtractionWithActionable(
      bool use_rich_extraction_with_actionable);

  // Sets whether to extract paid content.
  // This needs and will implicitly activate rich extraction.
  PageContextWrapperConfigBuilder& SetExtractPaidContent(
      bool extract_paid_content);

  // Sets whether to attempt to fix malformed paid content JSON.
  // This needs and will implicitly activate rich extraction.
  PageContextWrapperConfigBuilder& SetAttemptPaidContentJsonFixing(
      bool attempt_paid_content_json_fixing);

  // Sets whether to extract autofill metadata. Does the equivalent of the
  // kAnnotatedPageContentWithAutofillAnnotations kill switch in
  // components/optimization_guide/content/browser/page_content_proto_util.cc
  // for blink.
  PageContextWrapperConfigBuilder& SetExtractAutofill(bool extract_autofill);

  // Sets whether to apply Autofill credit card redaction to field values.
  // Note: If `kPageContextAutofillCreditCardRedactions` is enabled,
  // this setting is overridden to true upon `Build()`.
  PageContextWrapperConfigBuilder& SetExtractAutofillCreditCardRedactions(
      bool extract_autofill_credit_card_redactions);

  // Sets whether to include sensitive payments for redaction.
  // Note: If `kPageContextScreenshotSensitivePaymentRedaction` is enabled, this
  // setting is overridden to true upon `Build()`.
  PageContextWrapperConfigBuilder& SetIncludeSensitivePaymentsForRedaction(
      bool include_sensitive_payments_for_redaction);

  // Sets whether to apply Autofill OTP redactions to field values.
  // Note: If `kPageContextAutofillOtpRedactions` is enabled, this setting is
  // overridden to true upon `Build()`.
  PageContextWrapperConfigBuilder& SetExtractAutofillOtpRedactions(
      bool extract_autofill_otp_redactions);

  // Sets whether to apply password redactions to screenshot and geometry.
  // Note: If `kPageContextScreenshotPasswordRedaction` is enabled, this setting
  // is overridden to true upon `Build()`.
  PageContextWrapperConfigBuilder& SetExtractPasswordScreenshotRedactions(
      bool extract_password_screenshot_redactions);

  // Sets whether to block page context extraction on unsafe pages.
  PageContextWrapperConfigBuilder& SetBlockUnsafePages(bool block_unsafe_pages);

  // Sets whether to extract only same-site iframe data.
  PageContextWrapperConfigBuilder& SetIncludeSameSiteOnly(
      bool include_same_site_only);

  // Sets the policy controlling when a live snapshot is captured vs. retrieved
  // from cache. Defaults to
  // `SnapshotCachePolicy::kCaptureWhenVisibleOrUncached`.
  PageContextWrapperConfigBuilder& SetSnapshotCachePolicy(
      PageContextWrapperConfig::SnapshotCachePolicy snapshot_cache_policy);

  // Sets the image format used to encode the tab screenshot. Defaults to
  // `ScreenshotFormat::kPng`.
  PageContextWrapperConfigBuilder& SetScreenshotFormat(
      PageContextWrapperConfig::ScreenshotFormat screenshot_format);

  // Sets the compression quality (0.0 to 1.0) for the tab screenshot. Only used
  // for `ScreenshotFormat::kJpeg`, which uses 1.0 if unset.
  PageContextWrapperConfigBuilder& SetScreenshotQuality(float quality);

  // Sets whether HTTP(S) `application/pdf` tabs are allowed when extracting
  // APC. Defaults to false.
  //
  // TODO(crbug.com/600174435): Currently succeeds on iOS 26+. Fix to support
  // all OS versions.
  PageContextWrapperConfigBuilder& SetAllowPdfApc(bool allow_pdf_apc);

  // Returns the PageContextWrapperConfig.
  PageContextWrapperConfig Build() const;

 private:
  bool graft_cross_origin_frame_content_;
  bool use_rich_extraction_;
  bool use_rich_extraction_with_actionable_;
  bool extract_paid_content_;
  bool attempt_paid_content_json_fixing_;
  bool extract_autofill_;
  bool extract_autofill_credit_card_redactions_;
  bool include_sensitive_payments_for_redaction_;
  bool extract_autofill_otp_redactions_;
  bool extract_password_screenshot_redactions_;
  bool block_unsafe_pages_;
  bool include_same_site_only_;
  PageContextWrapperConfig::SnapshotCachePolicy snapshot_cache_policy_;
  PageContextWrapperConfig::ScreenshotFormat screenshot_format_;
  std::optional<float> screenshot_quality_;
  bool allow_pdf_apc_;
};

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_PROTO_WRAPPERS_PAGE_CONTEXT_WRAPPER_CONFIG_H_
