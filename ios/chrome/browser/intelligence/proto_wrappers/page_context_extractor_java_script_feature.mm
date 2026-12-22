// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/proto_wrappers/page_context_extractor_java_script_feature.h"

#import <string>

#import "base/functional/bind.h"
#import "base/functional/callback_helpers.h"
#import "base/json/json_reader.h"
#import "base/strings/strcat.h"
#import "base/strings/sys_string_conversions.h"
#import "base/task/thread_pool.h"
#import "base/values.h"
#import "components/autofill/ios/form_util/remote_frame_registration_java_script_feature.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/public/provider/chrome/browser/intelligence/proto_wrappers/page_context_wrapper_api.h"
#import "ios/web/public/js_messaging/java_script_feature_util.h"
#import "ios/web/public/js_messaging/web_frame.h"
#import "ios/web/public/js_messaging/web_frames_manager.h"
#import "url/gurl.h"
#import "url/origin.h"

// TODO(crbug.com/458081684): Move away from all autofill dependencies once
// the migration in ios/web is done for frame registration.

namespace {
constexpr char kScriptName[] = "page_context_extractor";
constexpr char kDetachLogicPlaceholder[] =
    "window.gCrWebPlaceholderPageContextShouldDetach";
constexpr char kActionableOptimizationPlaceholder[] =
    "window.gCrWebPlaceholderPageContextActionableOptimization";
constexpr char kShouldDetachPageContextKey[] = "shouldDetachPageContext";
constexpr char kEligibilityMetaTagsKey[] = "eligibilityMetaTags";
constexpr char kMetaTagNameKey[] = "name";
constexpr char kMetaTagContentKey[] = "content";

// Parses the JSON string into a base::Value.
std::optional<base::Value> ParseJSONExtractionResult(
    const std::string& json_string) {
  return base::JSONReader::Read(json_string, base::JSON_PARSE_RFC);
}

// Returns the `base::ListValue` of `<meta>` tag names requested by the
// provider for native eligibility checks on `frame`.
base::ListValue BuildEligibilityMetaTagNamesList(const web::WebFrame* frame) {
  base::ListValue names;
  for (const std::string& name :
       ios::provider::GetPageContextEligibilityMetaTagNames(
           PageContextExtractorJavaScriptFeature::GetEligibilityUrlForFrame(
               frame))) {
    names.Append(name);
  }
  return names;
}

// Returns the structured detach check result from JS, or `std::nullopt` on
// failure or unexpected return type.
std::optional<PageContextExtractorJavaScriptFeature::DetachCheckResult>
ProcessCheckShouldDetachResult(const base::Value* result) {
  if (!result || !result->is_dict()) {
    return std::nullopt;
  }
  const base::DictValue& dict = result->GetDict();
  std::optional<bool> should_detach =
      dict.FindBool(kShouldDetachPageContextKey);
  if (!should_detach.has_value()) {
    return std::nullopt;
  }
  PageContextExtractorJavaScriptFeature::DetachCheckResult parsed;
  parsed.should_detach = *should_detach;
  if (!parsed.should_detach) {
    parsed.meta_tags =
        PageContextExtractorJavaScriptFeature::ParseEligibilityMetaTags(dict);
  }
  return parsed;
}

// Parses the JSON extraction result asynchronously to avoid blocking the main
// UI thread during heavy JSON parsing. Then continue with the extraction
// process.
void ProcessJSONExtractionResult(
    base::OnceCallback<void(std::optional<base::Value>)> callback,
    const base::Value* result) {
  if (!result) {
    std::move(callback).Run(std::nullopt);
    return;
  }

  if (result->is_string()) {
    base::ThreadPool::PostTaskAndReplyWithResult(
        FROM_HERE, {base::TaskPriority::USER_VISIBLE},
        base::BindOnce(&ParseJSONExtractionResult, result->GetString()),
        std::move(callback));
  } else {
    // WebKit already parsed into the javascript result into a base::Value.
    // DetachData and null still go through this code.
    std::move(callback).Run(result->Clone());
  }
}

}  // namespace

PageContextExtractorJavaScriptFeature::DetachCheckResult::DetachCheckResult() =
    default;
PageContextExtractorJavaScriptFeature::DetachCheckResult::DetachCheckResult(
    const DetachCheckResult&) = default;
PageContextExtractorJavaScriptFeature::DetachCheckResult&
PageContextExtractorJavaScriptFeature::DetachCheckResult::operator=(
    const DetachCheckResult&) = default;
PageContextExtractorJavaScriptFeature::DetachCheckResult::DetachCheckResult(
    DetachCheckResult&&) noexcept = default;
PageContextExtractorJavaScriptFeature::DetachCheckResult&
PageContextExtractorJavaScriptFeature::DetachCheckResult::operator=(
    DetachCheckResult&&) noexcept = default;
PageContextExtractorJavaScriptFeature::DetachCheckResult::~DetachCheckResult() =
    default;

// static
GURL PageContextExtractorJavaScriptFeature::GetEligibilityUrlForFrame(
    const web::WebFrame* frame) {
  if (!frame) {
    return GURL();
  }
  const GURL& frame_url = frame->GetUrl();
  if (frame_url.SchemeIsHTTPOrHTTPS()) {
    return frame_url;
  }
  return frame->GetSecurityOrigin().GetURL();
}

// static
std::vector<ios::provider::PageContextMetaTag>
PageContextExtractorJavaScriptFeature::ParseEligibilityMetaTags(
    const base::DictValue& dict) {
  std::vector<ios::provider::PageContextMetaTag> tags;
  const base::ListValue* list = dict.FindList(kEligibilityMetaTagsKey);
  if (!list) {
    return tags;
  }
  tags.reserve(list->size());
  for (const base::Value& entry : *list) {
    if (!entry.is_dict()) {
      continue;
    }
    const base::DictValue& entry_dict = entry.GetDict();
    const std::string* name = entry_dict.FindString(kMetaTagNameKey);
    const std::string* content = entry_dict.FindString(kMetaTagContentKey);
    if (!name || !content) {
      continue;
    }
    tags.push_back({*name, *content});
  }
  return tags;
}

PageContextExtractorJavaScriptFeature*
PageContextExtractorJavaScriptFeature::GetInstance() {
  static base::NoDestructor<PageContextExtractorJavaScriptFeature> instance;
  return instance.get();
}

PageContextExtractorJavaScriptFeature::PageContextExtractorJavaScriptFeature()
    : web::JavaScriptFeature(
          web::ContentWorld::kIsolatedWorld,
          {web::JavaScriptFeature::FeatureScript::CreateWithFilename(
              kScriptName,
              web::JavaScriptFeature::FeatureScript::InjectionTime::
                  kDocumentStart,
              web::JavaScriptFeature::FeatureScript::TargetFrames::kAllFrames,
              web::JavaScriptFeature::FeatureScript::ReinjectionBehavior::
                  kInjectOncePerWindow,
              base::BindRepeating(
                  &PageContextExtractorJavaScriptFeature::GetReplacements,
                  base::Unretained(this)))},
          {autofill::RemoteFrameRegistrationJavaScriptFeature::GetInstance()}) {
}

PageContextExtractorJavaScriptFeature::
    ~PageContextExtractorJavaScriptFeature() = default;

web::JavaScriptFeature::FeatureScript::PlaceholderReplacements
PageContextExtractorJavaScriptFeature::GetReplacements() {
  std::u16string detach_script_block =
      base::StrCat({u"((window, document) => { ",
                    ios::provider::GetPageContextShouldDetachScript(), u" })"});
  return @{
    base::SysUTF8ToNSString(kDetachLogicPlaceholder) :
        base::SysUTF16ToNSString(detach_script_block),
    base::SysUTF8ToNSString(kActionableOptimizationPlaceholder) :
            IsPageContextActionableOptimizationEnabled() ? @"true" : @"false",
  };
}

void PageContextExtractorJavaScriptFeature::ExtractPageContext(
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
    base::OnceCallback<void(std::optional<base::Value>)> callback) {
  // TODO(crbug.com/464503759): Use one single config to pass all the
  // parameters.
  base::ListValue parameters;
  parameters.Append(nonce);
  parameters.Append(include_cross_origin_frame_content);
  parameters.Append(use_rich_extraction);
  parameters.Append(use_rich_extraction_with_actionable);
  parameters.Append(extract_paid_content);
  parameters.Append(attempt_paid_content_json_fixing);
  parameters.Append(include_sensitive_payments_for_redaction);
  parameters.Append(extract_autofill_otp_redactions);
  parameters.Append(extract_password_screenshot_redactions);
  parameters.Append(IsPageContextPreserveRenderedWhitespaceEnabled());
  parameters.Append(BuildEligibilityMetaTagNamesList(frame));
  CallJavaScriptFunction(
      frame, "pageContextExtractor.extractPageContext", parameters,
      base::BindOnce(&ProcessJSONExtractionResult, std::move(callback)),
      timeout);
}

void PageContextExtractorJavaScriptFeature::CheckShouldDetach(
    web::WebFrame* frame,
    base::TimeDelta timeout,
    base::OnceCallback<void(std::optional<DetachCheckResult>)> callback) {
  if (!frame) {
    std::move(callback).Run(std::nullopt);
    return;
  }
  base::ListValue parameters;
  parameters.Append(BuildEligibilityMetaTagNamesList(frame));
  auto [on_called, on_not_called] =
      base::SplitOnceCallback(std::move(callback));
  if (!CallJavaScriptFunction(frame, "pageContextExtractor.checkShouldDetach",
                              parameters,
                              base::BindOnce(&ProcessCheckShouldDetachResult)
                                  .Then(std::move(on_called)),
                              timeout)) {
    std::move(on_not_called).Run(std::nullopt);
  }
}
