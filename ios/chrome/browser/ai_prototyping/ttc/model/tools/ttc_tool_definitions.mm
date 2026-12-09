// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/ai_prototyping/ttc/model/tools/ttc_tool_definitions.h"

#import <utility>
#import <vector>

#import "base/values.h"
#import "components/actor/core/tool_declaration.h"

namespace {

// JSON schema keys and type strings, sorted alphabetically.
constexpr char kBooleanType[] = "boolean";
constexpr char kDescriptionKey[] = "description";
constexpr char kDirectionKey[] = "direction";
constexpr char kEnumKey[] = "enum";
constexpr char kGranularityKey[] = "granularity";
constexpr char kIntegerType[] = "integer";
constexpr char kNewTabKey[] = "new_tab";
constexpr char kNodeIdKey[] = "node_id";
constexpr char kObjectType[] = "object";
constexpr char kPropertiesKey[] = "properties";
constexpr char kRequiredKey[] = "required";
constexpr char kStringType[] = "string";
constexpr char kTextKey[] = "text";
constexpr char kTypeKey[] = "type";
constexpr char kUrlKey[] = "url";
constexpr char kValueKey[] = "value";

}  // namespace

namespace ttc {

// Note: All tool descriptions below are schema definitions passed to the
// backend for function calling, not user-facing UI strings.
// User-visible UI elements displaying tool activity must use l10n_util.
std::vector<ToolDefinition> GetDefaultToolDefinitions() {
  std::vector<ToolDefinition> tools;

  actor::ToolDeclaration click_element(
      kToolClickElement, "Clicks an interactive element on the current page.",
      base::DictValue()
          .Set(kTypeKey, kObjectType)
          .Set(kPropertiesKey,
               base::DictValue().Set(
                   kNodeIdKey,
                   base::DictValue()
                       .Set(kTypeKey, kIntegerType)
                       .Set(kDescriptionKey,
                            "The DOM node ID of the element to click.")))
          .Set(kRequiredKey, base::ListValue().Append(kNodeIdKey)),
      {{kNodeIdKey, actor::ArgumentResolution::kDomNode}});
  tools.emplace_back(std::move(click_element),
                     ToolDefinition::Behavior::kBlocking,
                     ToolDefinition::Verbalization::kSilentAction);

  // The tool takes no arguments, so its schema is left empty.
  actor::ToolDeclaration close_current_tab(kToolCloseCurrentTab,
                                           "Closes the currently active tab.",
                                           base::DictValue(), {});
  tools.emplace_back(std::move(close_current_tab),
                     ToolDefinition::Behavior::kBlocking,
                     ToolDefinition::Verbalization::kSilentAction);

  // The tool takes no arguments, so its schema is left empty.
  actor::ToolDeclaration close_session(kToolCloseSession,
                                       "Ends and closes the active session.",
                                       base::DictValue(), {});
  tools.emplace_back(std::move(close_session),
                     ToolDefinition::Behavior::kBlocking,
                     ToolDefinition::Verbalization::kSilentAction);

  // The tool takes no arguments, so its schema is left empty.
  actor::ToolDeclaration create_tab(
      kToolCreateTab, "Creates and opens a new tab in the browser.",
      base::DictValue(), {});
  tools.emplace_back(std::move(create_tab), ToolDefinition::Behavior::kBlocking,
                     ToolDefinition::Verbalization::kSilentAction);

  // The tool takes no arguments, so its schema is left empty.
  actor::ToolDeclaration go_back(kToolGoBack,
                                 "Go back to the previous page in history.",
                                 base::DictValue(), {});
  tools.emplace_back(std::move(go_back), ToolDefinition::Behavior::kBlocking,
                     ToolDefinition::Verbalization::kSilentAction);

  // The tool takes no arguments, so its schema is left empty.
  actor::ToolDeclaration go_forward(kToolGoForward,
                                    "Go forward to the next page in history.",
                                    base::DictValue(), {});
  tools.emplace_back(std::move(go_forward), ToolDefinition::Behavior::kBlocking,
                     ToolDefinition::Verbalization::kSilentAction);

  actor::ToolDeclaration open_url(
      kToolOpenUrl, "Opens a URL in the browser.",
      base::DictValue()
          .Set(kTypeKey, kObjectType)
          .Set(kPropertiesKey,
               base::DictValue()
                   .Set(kUrlKey, base::DictValue()
                                     .Set(kTypeKey, kStringType)
                                     .Set(kDescriptionKey,
                                          "The complete URL to open (e.g. "
                                          "\"https://example.com\")."))
                   .Set(kNewTabKey,
                        base::DictValue()
                            .Set(kTypeKey, kBooleanType)
                            .Set(kDescriptionKey,
                                 "If true, opens the URL in a new tab; "
                                 "otherwise, navigates the current tab.")))
          .Set(kRequiredKey,
               base::ListValue().Append(kUrlKey).Append(kNewTabKey)),
      {});
  tools.emplace_back(std::move(open_url), ToolDefinition::Behavior::kBlocking,
                     ToolDefinition::Verbalization::kSilentAction);

  actor::ToolDeclaration scroll_page(
      kToolScrollPage,
      "Scrolls the current page or a scrollable element in the specified "
      "direction.",
      base::DictValue()
          .Set(kTypeKey, kObjectType)
          .Set(kPropertiesKey,
               base::DictValue()
                   .Set(kGranularityKey,
                        base::DictValue()
                            .Set(kTypeKey, kStringType)
                            .Set(kEnumKey,
                                 base::ListValue().Append("page").Append(
                                     "document"))
                            .Set(kDescriptionKey,
                                 "Scroll distance granularity: \"page\" or "
                                 "\"document\"."))
                   .Set(kDirectionKey,
                        base::DictValue()
                            .Set(kTypeKey, kStringType)
                            .Set(kEnumKey, base::ListValue()
                                               .Append("up")
                                               .Append("down")
                                               .Append("left")
                                               .Append("right"))
                            .Set(kDescriptionKey,
                                 "The direction to scroll: \"up\", \"down\", "
                                 "\"left\", or \"right\"."))
                   .Set(kNodeIdKey,
                        base::DictValue()
                            .Set(kTypeKey, kIntegerType)
                            .Set(kDescriptionKey,
                                 "The DOM node ID of the scrollable element, "
                                 "or 0 to scroll the main viewport.")))
          .Set(kRequiredKey, base::ListValue()
                                 .Append(kGranularityKey)
                                 .Append(kDirectionKey)
                                 .Append(kNodeIdKey)),
      {{kNodeIdKey, actor::ArgumentResolution::kDomNode}});
  tools.emplace_back(std::move(scroll_page),
                     ToolDefinition::Behavior::kBlocking,
                     ToolDefinition::Verbalization::kSilentAction);

  actor::ToolDeclaration select_option(
      kToolSelectOption,
      "Selects an option in a dropdown or select element on the current "
      "page.",
      base::DictValue()
          .Set(kTypeKey, kObjectType)
          .Set(kPropertiesKey,
               base::DictValue()
                   .Set(kNodeIdKey,
                        base::DictValue()
                            .Set(kTypeKey, kIntegerType)
                            .Set(kDescriptionKey,
                                 "The DOM node ID of the select element."))
                   .Set(kValueKey,
                        base::DictValue()
                            .Set(kTypeKey, kStringType)
                            .Set(kDescriptionKey,
                                 "The value of the option to select.")))
          .Set(kRequiredKey,
               base::ListValue().Append(kNodeIdKey).Append(kValueKey)),
      {{kNodeIdKey, actor::ArgumentResolution::kDomNode}});
  tools.emplace_back(std::move(select_option),
                     ToolDefinition::Behavior::kBlocking,
                     ToolDefinition::Verbalization::kSilentAction);

  actor::ToolDeclaration set_text(
      kToolSetText,
      "Enters text into an input or editable element on the current page.",
      base::DictValue()
          .Set(kTypeKey, kObjectType)
          .Set(kPropertiesKey,
               base::DictValue()
                   .Set(kNodeIdKey,
                        base::DictValue()
                            .Set(kTypeKey, kIntegerType)
                            .Set(kDescriptionKey,
                                 "The DOM node ID of the input element."))
                   .Set(kTextKey,
                        base::DictValue()
                            .Set(kTypeKey, kStringType)
                            .Set(kDescriptionKey,
                                 "The text to enter into the element.")))
          .Set(kRequiredKey,
               base::ListValue().Append(kNodeIdKey).Append(kTextKey)),
      {{kNodeIdKey, actor::ArgumentResolution::kDomNode}});
  tools.emplace_back(std::move(set_text), ToolDefinition::Behavior::kBlocking,
                     ToolDefinition::Verbalization::kSilentAction);

  return tools;
}

}  // namespace ttc
