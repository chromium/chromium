// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/proto_wrappers/page_context_wrapper_config.h"

#import "base/check.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/intelligence/proto_wrappers/metrics_constants.h"

PageContextWrapperConfig::PageContextWrapperConfig(
    const PageContextWrapperConfig&) = default;
PageContextWrapperConfig& PageContextWrapperConfig::operator=(
    const PageContextWrapperConfig&) = default;
PageContextWrapperConfig::~PageContextWrapperConfig() = default;

PageContextWrapperConfig::PageContextWrapperConfig(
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
    bool allow_pdf_apc)
    : graft_cross_origin_frame_content_(graft_cross_origin_frame_content),
      use_rich_extraction_(use_rich_extraction),
      use_rich_extraction_with_actionable_(use_rich_extraction_with_actionable),
      extract_paid_content_(extract_paid_content),
      attempt_paid_content_json_fixing_(attempt_paid_content_json_fixing),
      extract_autofill_(extract_autofill),
      extract_autofill_credit_card_redactions_(
          extract_autofill_credit_card_redactions),
      include_sensitive_payments_for_redaction_(
          include_sensitive_payments_for_redaction),
      extract_autofill_otp_redactions_(extract_autofill_otp_redactions),
      extract_password_screenshot_redactions_(
          extract_password_screenshot_redactions),
      block_unsafe_pages_(block_unsafe_pages),
      include_same_site_only_(include_same_site_only),
      snapshot_cache_policy_(snapshot_cache_policy),
      screenshot_format_(screenshot_format),
      screenshot_quality_(screenshot_quality),
      allow_pdf_apc_(allow_pdf_apc) {}

bool PageContextWrapperConfig::graft_cross_origin_frame_content() const {
  return graft_cross_origin_frame_content_ || use_rich_extraction();
}

bool PageContextWrapperConfig::use_rich_extraction() const {
  return use_rich_extraction_ || use_rich_extraction_with_actionable_ ||
         extract_paid_content_ || attempt_paid_content_json_fixing_ ||
         extract_autofill_;
}

bool PageContextWrapperConfig::use_rich_extraction_with_actionable() const {
  return use_rich_extraction_with_actionable_;
}

bool PageContextWrapperConfig::extract_autofill() const {
  return extract_autofill_;
}

bool PageContextWrapperConfig::extract_autofill_credit_card_redactions() const {
  return extract_autofill_credit_card_redactions_;
}

bool PageContextWrapperConfig::include_same_site_only() const {
  return include_same_site_only_;
}

PageContextWrapperConfig::SnapshotCachePolicy
PageContextWrapperConfig::snapshot_cache_policy() const {
  return snapshot_cache_policy_;
}

PageContextWrapperConfig::ScreenshotFormat
PageContextWrapperConfig::screenshot_format() const {
  return screenshot_format_;
}

std::optional<float> PageContextWrapperConfig::screenshot_quality() const {
  return screenshot_quality_;
}

std::string PageContextWrapperConfig::screenshot_mime_type() const {
  switch (screenshot_format_) {
    case ScreenshotFormat::kPng:
      return "image/png";
    case ScreenshotFormat::kJpeg:
      return "image/jpeg";
  }
}

std::string PageContextWrapperConfig::GetApcConfigVariant() const {
  if (use_rich_extraction_with_actionable()) {
    return kPageContextAPCConfigVariantRichActionable;
  }
  if (use_rich_extraction()) {
    return kPageContextAPCConfigVariantRich;
  }
  return kPageContextAPCConfigVariantInnerText;
}

bool PageContextWrapperConfig::extract_paid_content() const {
  return extract_paid_content_;
}

bool PageContextWrapperConfig::attempt_paid_content_json_fixing() const {
  return attempt_paid_content_json_fixing_;
}

bool PageContextWrapperConfig::include_sensitive_payments_for_redaction()
    const {
  return include_sensitive_payments_for_redaction_;
}

bool PageContextWrapperConfig::extract_autofill_otp_redactions() const {
  return extract_autofill_otp_redactions_;
}

bool PageContextWrapperConfig::extract_password_screenshot_redactions() const {
  return extract_password_screenshot_redactions_;
}

bool PageContextWrapperConfig::block_unsafe_pages() const {
  return block_unsafe_pages_;
}

bool PageContextWrapperConfig::allow_pdf_apc() const {
  return allow_pdf_apc_;
}

PageContextWrapperConfigBuilder::PageContextWrapperConfigBuilder() {
  graft_cross_origin_frame_content_ = false;
  use_rich_extraction_ = false;
  use_rich_extraction_with_actionable_ = false;
  extract_paid_content_ = false;
  attempt_paid_content_json_fixing_ = false;
  extract_autofill_ = false;
  extract_autofill_credit_card_redactions_ = false;
  include_sensitive_payments_for_redaction_ = false;
  extract_autofill_otp_redactions_ = false;
  extract_password_screenshot_redactions_ = false;
  block_unsafe_pages_ = true;
  include_same_site_only_ = false;
  snapshot_cache_policy_ = PageContextWrapperConfig::SnapshotCachePolicy::
      kCaptureWhenVisibleOrUncached;
  screenshot_format_ = PageContextWrapperConfig::ScreenshotFormat::kPng;
  allow_pdf_apc_ = false;
}

PageContextWrapperConfigBuilder::~PageContextWrapperConfigBuilder() = default;

PageContextWrapperConfigBuilder&
PageContextWrapperConfigBuilder::SetGraftCrossOriginFrameContent(
    bool graft_cross_origin_frame_content) {
  graft_cross_origin_frame_content_ = graft_cross_origin_frame_content;
  return *this;
}

PageContextWrapperConfigBuilder&
PageContextWrapperConfigBuilder::SetUseRichExtraction(
    bool use_rich_extraction) {
  use_rich_extraction_ = use_rich_extraction;
  return *this;
}

PageContextWrapperConfigBuilder&
PageContextWrapperConfigBuilder::SetDefaultRichExtraction(
    bool use_rich_extraction) {
  use_rich_extraction_ = use_rich_extraction;
  graft_cross_origin_frame_content_ = use_rich_extraction;
  extract_paid_content_ = use_rich_extraction;
  return *this;
}

PageContextWrapperConfigBuilder&
PageContextWrapperConfigBuilder::SetUseRichExtractionWithActionable(
    bool use_rich_extraction_with_actionable) {
  use_rich_extraction_with_actionable_ = use_rich_extraction_with_actionable;
  return *this;
}

PageContextWrapperConfigBuilder&
PageContextWrapperConfigBuilder::SetExtractPaidContent(
    bool extract_paid_content) {
  extract_paid_content_ = extract_paid_content;
  return *this;
}

PageContextWrapperConfigBuilder&
PageContextWrapperConfigBuilder::SetAttemptPaidContentJsonFixing(
    bool attempt_paid_content_json_fixing) {
  attempt_paid_content_json_fixing_ = attempt_paid_content_json_fixing;
  return *this;
}

PageContextWrapperConfigBuilder&
PageContextWrapperConfigBuilder::SetExtractAutofill(bool extract_autofill) {
  extract_autofill_ = extract_autofill;
  return *this;
}

PageContextWrapperConfigBuilder&
PageContextWrapperConfigBuilder::SetExtractAutofillCreditCardRedactions(
    bool extract_autofill_credit_card_redactions) {
  extract_autofill_credit_card_redactions_ =
      extract_autofill_credit_card_redactions;
  return *this;
}

PageContextWrapperConfigBuilder&
PageContextWrapperConfigBuilder::SetIncludeSensitivePaymentsForRedaction(
    bool include_sensitive_payments_for_redaction) {
  include_sensitive_payments_for_redaction_ =
      include_sensitive_payments_for_redaction;
  return *this;
}

PageContextWrapperConfigBuilder&
PageContextWrapperConfigBuilder::SetExtractAutofillOtpRedactions(
    bool extract_autofill_otp_redactions) {
  extract_autofill_otp_redactions_ = extract_autofill_otp_redactions;
  return *this;
}

PageContextWrapperConfigBuilder&
PageContextWrapperConfigBuilder::SetExtractPasswordScreenshotRedactions(
    bool extract_password_screenshot_redactions) {
  extract_password_screenshot_redactions_ =
      extract_password_screenshot_redactions;
  return *this;
}

PageContextWrapperConfigBuilder&
PageContextWrapperConfigBuilder::SetBlockUnsafePages(bool block_unsafe_pages) {
  block_unsafe_pages_ = block_unsafe_pages;
  return *this;
}

PageContextWrapperConfigBuilder&
PageContextWrapperConfigBuilder::SetIncludeSameSiteOnly(
    bool include_same_site_only) {
  include_same_site_only_ = include_same_site_only;
  return *this;
}

PageContextWrapperConfigBuilder&
PageContextWrapperConfigBuilder::SetSnapshotCachePolicy(
    PageContextWrapperConfig::SnapshotCachePolicy snapshot_cache_policy) {
  snapshot_cache_policy_ = snapshot_cache_policy;
  return *this;
}

PageContextWrapperConfigBuilder&
PageContextWrapperConfigBuilder::SetScreenshotFormat(
    PageContextWrapperConfig::ScreenshotFormat screenshot_format) {
  screenshot_format_ = screenshot_format;
  return *this;
}

PageContextWrapperConfigBuilder&
PageContextWrapperConfigBuilder::SetScreenshotQuality(float quality) {
  CHECK(quality >= 0.0f && quality <= 1.0f);
  screenshot_quality_ = quality;
  return *this;
}

PageContextWrapperConfigBuilder&
PageContextWrapperConfigBuilder::SetAllowPdfApc(bool allow_pdf_apc) {
  allow_pdf_apc_ = allow_pdf_apc;
  return *this;
}

PageContextWrapperConfig PageContextWrapperConfigBuilder::Build() const {
  bool extract_autofill_credit_card_redactions =
      extract_autofill_credit_card_redactions_ ||
      IsPageContextAutofillCreditCardRedactionsEnabled();
  bool include_sensitive_payments_for_redaction =
      include_sensitive_payments_for_redaction_ ||
      IsPageContextScreenshotSensitivePaymentRedactionEnabled();
  bool extract_autofill_otp_redactions =
      extract_autofill_otp_redactions_ ||
      IsPageContextAutofillOtpRedactionsEnabled();
  bool extract_password_screenshot_redactions =
      extract_password_screenshot_redactions_ ||
      IsPageContextScreenshotPasswordRedactionEnabled();

  return PageContextWrapperConfig(
      graft_cross_origin_frame_content_, use_rich_extraction_,
      use_rich_extraction_with_actionable_, extract_paid_content_,
      attempt_paid_content_json_fixing_, extract_autofill_,
      extract_autofill_credit_card_redactions,
      include_sensitive_payments_for_redaction, extract_autofill_otp_redactions,
      extract_password_screenshot_redactions, block_unsafe_pages_,
      include_same_site_only_, snapshot_cache_policy_, screenshot_format_,
      screenshot_quality_, allow_pdf_apc_);
}
