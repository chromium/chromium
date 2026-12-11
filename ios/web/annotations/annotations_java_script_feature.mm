// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/web/annotations/annotations_java_script_feature.h"

#import <UIKit/UIKit.h>

#import <cstddef>
#import <initializer_list>
#import <string_view>
#import <utility>
#import <vector>

#import "base/logging.h"
#import "base/metrics/histogram_macros.h"
#import "base/no_destructor.h"
#import "base/strings/sys_string_conversions.h"
#import "components/shared_highlighting/ios/parsing_utils.h"
#import "ios/web/annotations/annotations_text_manager_impl.h"
#import "ios/web/common/features.h"
#import "ios/web/public/js_messaging/script_message.h"
#import "ios/web/public/js_messaging/script_message_dict_value.h"
#import "ios/web/public/js_messaging/script_message_list_value.h"
#import "ios/web/public/js_messaging/script_message_value.h"
#import "ios/web/public/js_messaging/web_frame.h"
#import "ios/web/public/js_messaging/web_frames_manager.h"

namespace {
const char kScriptName[] = "text_main";
const char kScriptHandlerName[] = "annotations";

web::AnnotationsJavaScriptFeature* g_instance_for_testing = nullptr;

web::JavaScriptFeature::FeatureScript::PlaceholderReplacements
GetAnnotationsReplacements(bool trusted_event_check_enabled) {
  return @{
    @"{{SkipTrustedCheckForTesting}}" : trusted_event_check_enabled ? @"false"
                                                                    : @"true"
  };
}

// Returns whether all the keys in `dict` are contained in `allowed_keys`.
// `allowed_keys` must contain distinct keys.
bool HasOnlyAllowedKeys(const web::ScriptMessageDictValue& dict,
                        std::initializer_list<std::string_view> allowed_keys) {
  if (dict.size() > allowed_keys.size()) {
    return false;
  }
  size_t matched_keys = 0;
  for (std::string_view key : allowed_keys) {
    if (dict.contains(key)) {
      ++matched_keys;
    }
  }
  return matched_keys == dict.size();
}

// Validates and converts the `metadata` dictionary from an
// `annotations.extractedText` message into a `base::DictValue`. Returns
// `std::nullopt` if `metadata` contains disallowed keys or oversized string
// values.
std::optional<base::DictValue> ParseMetadata(
    const web::ScriptMessageDictValue& metadata) {
  base::DictValue metadata_dict;
  for (const auto& [key, value] : metadata) {
    if (key == "htmlLang" || key == "httpContentLanguage") {
      if (value.type() == base::Value::Type::STRING) {
        const std::string& str = value.GetValue().GetString();
        if (str.size() > web::kMaxAnnotationsMetadataLength) {
          return std::nullopt;
        }
        metadata_dict.Set(key, str);
      }
    } else if (key == "wkNoTelephone" || key == "wkNoEmail" ||
               key == "wkNoAddress" || key == "wkNoDate" || key == "wkNoUnit") {
      if (value.type() == base::Value::Type::BOOLEAN) {
        metadata_dict.Set(key, value.GetValue().GetBool());
      }
    } else {
      return std::nullopt;
    }
  }
  return metadata_dict;
}

// Validates an `annotations.extractedText` message payload and forwards it to
// `manager`. Invalid or oversized payloads are ignored.
void HandleExtractedText(web::WebState* web_state,
                         const web::ScriptMessageDictValue& dict,
                         web::AnnotationsTextManagerImpl* manager) {
  if (!HasOnlyAllowedKeys(dict, {"command", "text", "seqId", "metadata"})) {
    return;
  }
  std::optional<std::string> text = dict.FindString("text");
  std::optional<double> seq_id = dict.FindDouble("seqId");
  std::optional<web::ScriptMessageDictValue> metadata =
      dict.FindDict("metadata");
  if (!text || !seq_id || !metadata) {
    return;
  }
  if (text->size() > web::kMaxAnnotationsTextLength) {
    return;
  }
  std::optional<base::DictValue> metadata_dict = ParseMetadata(*metadata);
  if (!metadata_dict) {
    return;
  }
  manager->OnTextExtracted(web_state, *text, static_cast<int>(seq_id.value()),
                           *metadata_dict);
}

// Converts the `cancelled` list from an `annotations.decoratingComplete`
// message into a `base::ListValue`, keeping only string entries.
base::ListValue ParseCancelledList(web::ScriptMessageListValue cancelled) {
  base::ListValue cancelled_list;
  for (const web::ScriptMessageValue& item : cancelled) {
    if (item.type() == base::Value::Type::STRING) {
      cancelled_list.Append(item.GetValue().GetString());
    }
  }
  return cancelled_list;
}

// Validates an `annotations.decoratingComplete` message payload and forwards
// the decoration results to `manager`. Invalid payloads are ignored.
void HandleDecoratingComplete(web::WebState* web_state,
                              const web::ScriptMessageDictValue& dict,
                              web::AnnotationsTextManagerImpl* manager) {
  if (!HasOnlyAllowedKeys(dict, {"command", "annotations", "successes",
                                 "failures", "cancelled"})) {
    return;
  }
  std::optional<double> optional_annotations = dict.FindDouble("annotations");
  std::optional<double> optional_successes = dict.FindDouble("successes");
  std::optional<double> optional_failures = dict.FindDouble("failures");
  std::optional<web::ScriptMessageListValue> cancelled =
      dict.FindList("cancelled");
  if (!optional_annotations || !optional_successes || !optional_failures ||
      !cancelled) {
    return;
  }
  base::ListValue cancelled_list = ParseCancelledList(std::move(*cancelled));
  int annotations = static_cast<int>(optional_annotations.value());
  int successes = static_cast<int>(optional_successes.value());
  int failures = static_cast<int>(optional_failures.value());
  manager->OnDecorated(web_state, annotations, successes, failures,
                       cancelled_list);
}

// Returns whether an `annotations.onClick` `script_message` is allowed to
// trigger native UI. When `trusted_event_check_enabled` is true, requires
// either active user interaction or VoiceOver.
bool IsClickAllowed(const web::ScriptMessage& script_message,
                    bool trusted_event_check_enabled) {
  return !trusted_event_check_enabled || script_message.is_user_interacting() ||
         UIAccessibilityIsVoiceOverRunning();
}

// Validates an `annotations.onClick` message payload and forwards non-cancelled
// user taps to `manager`. Invalid payloads are ignored.
void HandleClick(web::WebState* web_state,
                 const web::ScriptMessageDictValue& dict,
                 web::AnnotationsTextManagerImpl* manager) {
  if (!HasOnlyAllowedKeys(dict,
                          {"command", "data", "rect", "text", "cancel"})) {
    return;
  }
  std::optional<std::string> data = dict.FindString("data");
  std::optional<web::ScriptMessageDictValue> rect_dict = dict.FindDict("rect");
  std::optional<CGRect> rect =
      rect_dict ? shared_highlighting::ParseRect(*rect_dict) : std::nullopt;
  std::optional<std::string> text = dict.FindString("text");
  std::optional<bool> cancel = dict.FindBool("cancel");
  if (!data || !rect || !text || !cancel) {
    return;
  }
  UMA_HISTOGRAM_BOOLEAN("IOS.Annotations.UserTap.Cancelled", *cancel);
  if (!*cancel) {
    manager->OnClick(
        web_state, *text,
        shared_highlighting::ConvertToBrowserRect(*rect, web_state), *data);
  }
}

}  // namespace

namespace web {

AnnotationsJavaScriptFeature::AnnotationsJavaScriptFeature()
    : AnnotationsJavaScriptFeature(true) {}

AnnotationsJavaScriptFeature::AnnotationsJavaScriptFeature(
    bool trusted_event_check_enabled)
    : JavaScriptFeature(
          ContentWorld::kIsolatedWorld,
          {FeatureScript::CreateWithFilename(
              kScriptName,
              FeatureScript::InjectionTime::kDocumentStart,
              FeatureScript::TargetFrames::kMainFrame,
              FeatureScript::ReinjectionBehavior::kInjectOncePerWindow,
              base::BindRepeating(&GetAnnotationsReplacements,
                                  trusted_event_check_enabled))}),
      trusted_event_check_enabled_(trusted_event_check_enabled) {}

AnnotationsJavaScriptFeature::~AnnotationsJavaScriptFeature() = default;

// static
AnnotationsJavaScriptFeature* AnnotationsJavaScriptFeature::GetInstance() {
  if (g_instance_for_testing) {
    return g_instance_for_testing;
  }
  static base::NoDestructor<AnnotationsJavaScriptFeature> instance;
  return instance.get();
}

// static
void AnnotationsJavaScriptFeature::SetInstanceForTesting(
    AnnotationsJavaScriptFeature* instance) {
  g_instance_for_testing = instance;
}

void AnnotationsJavaScriptFeature::ExtractText(WebState* web_state,
                                               int maximum_text_length,
                                               int seq_id) {
  DCHECK(web_state);
  WebFrame* frame = GetWebFramesManager(web_state)->GetMainWebFrame();
  if (!frame) {
    return;
  }

  base::ListValue parameters;
  parameters.Append(maximum_text_length);
  CallJavaScriptFunction(frame, "annotations.start", parameters);
}

void AnnotationsJavaScriptFeature::DecorateAnnotations(WebState* web_state,
                                                       base::Value& annotations,
                                                       int seq_id) {
  DCHECK(web_state);
  WebFrame* frame = GetWebFramesManager(web_state)->GetMainWebFrame();
  if (!frame) {
    return;
  }

  base::ListValue parameters;
  parameters.Append(std::move(annotations));
  parameters.Append(seq_id);
  CallJavaScriptFunction(frame, "annotations.decorateAnnotations", parameters);
}

void AnnotationsJavaScriptFeature::RemoveDecorations(WebState* web_state) {
  DCHECK(web_state);
  WebFrame* frame = GetWebFramesManager(web_state)->GetMainWebFrame();
  if (!frame) {
    return;
  }

  CallJavaScriptFunction(frame, "annotations.removeDecorations", {});
}

void AnnotationsJavaScriptFeature::RemoveDecorationsWithType(
    WebState* web_state,
    const std::string& type) {
  DCHECK(web_state);
  WebFrame* frame = GetWebFramesManager(web_state)->GetMainWebFrame();
  if (!frame) {
    return;
  }

  base::ListValue parameters;
  parameters.Append(std::move(type));

  CallJavaScriptFunction(frame, "annotations.removeDecorationsWithType",
                         parameters);
}

void AnnotationsJavaScriptFeature::ScriptMessageReceived(
    WebState* web_state,
    const ScriptMessage& script_message) {
  if (!script_message.is_main_frame()) {
    return;
  }

  AnnotationsTextManagerImpl* manager =
      static_cast<AnnotationsTextManagerImpl*>(
          AnnotationsTextManager::FromWebState(web_state));
  if (!manager) {
    return;
  }

  // Discard messages if malformed.
  const ScriptMessageDictValue* dict = script_message.body().GetIfDict();
  if (!dict) {
    return;
  }
  std::optional<std::string> command = dict->FindString("command");
  if (!command) {
    return;
  }

  // Discard messages if we've navigated away.
  auto sender_url = script_message.request_url();
  GURL current_url = web_state->GetLastCommittedURL();
  if (!sender_url || !(*sender_url).EqualsIgnoringRef(current_url)) {
    return;
  }

  // Handle command execution.
  if (*command == "annotations.extractedText") {
    HandleExtractedText(web_state, *dict, manager);
  } else if (*command == "annotations.decoratingComplete") {
    HandleDecoratingComplete(web_state, *dict, manager);
  } else if (*command == "annotations.onClick") {
    if (IsClickAllowed(script_message, trusted_event_check_enabled_)) {
      HandleClick(web_state, *dict, manager);
    }
  }
}

std::optional<std::string>
AnnotationsJavaScriptFeature::GetScriptMessageHandlerName() const {
  return kScriptHandlerName;
}

}  // namespace web
