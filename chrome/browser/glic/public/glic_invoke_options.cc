// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/public/glic_invoke_options.h"

#include <cstddef>
#include <string_view>
#include <utility>

#include "base/check.h"
#include "base/notreached.h"
#include "chrome/browser/glic/public/glic_instance.h"
#include "third_party/abseil-cpp/absl/functional/overload.h"

namespace glic {

ConversationId::ConversationId(std::string conversation_id)
    : conversation_id(std::move(conversation_id)) {}
ConversationId::ConversationId(std::string conversation_id,
                               std::optional<std::string> turn_id)
    : conversation_id(std::move(conversation_id)),
      turn_id(std::move(turn_id)) {}
ConversationId::~ConversationId() = default;
ConversationId::ConversationId(const ConversationId&) = default;
ConversationId& ConversationId::operator=(const ConversationId&) = default;

ZssConfig::ZssConfig() = default;
ZssConfig::ZssConfig(std::optional<std::string> additional_content)
    : additional_content(std::move(additional_content)) {}
ZssConfig::~ZssConfig() = default;
ZssConfig::ZssConfig(const ZssConfig&) = default;
ZssConfig& ZssConfig::operator=(const ZssConfig&) = default;

AdditionalTabContext::AdditionalTabContext(
    glic::mojom::AdditionalContextPtr context,
    content::GlobalRenderFrameHostId source_rfh_id,
    PolicyCheck policy_check)
    : context(std::move(context)),
      source_rfh_id(source_rfh_id),
      policy_check(policy_check) {}
AdditionalTabContext::~AdditionalTabContext() = default;
AdditionalTabContext::AdditionalTabContext(const AdditionalTabContext& other)
    : context(mojo::Clone(other.context)),
      source_rfh_id(other.source_rfh_id),
      policy_check(other.policy_check) {}
AdditionalTabContext& AdditionalTabContext::operator=(
    const AdditionalTabContext& other) {
  if (this != &other) {
    context = mojo::Clone(other.context);
    source_rfh_id = other.source_rfh_id;
    policy_check = other.policy_check;
  }
  return *this;
}

Target::Target() = default;
Target::Target(Target&&) = default;
Target& Target::operator=(Target&&) = default;
Target::~Target() = default;

Target::Target(tabs::TabInterface& tab)
    : surface(ExistingTab{tab.GetHandle()}) {}

Target::Target(BrowserWindowInterface* window) : surface(NewTab{window}) {}

Target::Target(NewTab new_tab) : surface(std::move(new_tab)) {}

Target::Target(LastActiveOrNew last_active_or_new)
    : surface(std::move(last_active_or_new)) {}

Target::Target(tabs::TabInterface& tab,
               std::variant<DefaultConversation,
                            NewConversation,
                            ConversationId,
                            InstanceId> conversation)
    : surface(ExistingTab{tab.GetHandle()}),
      conversation(std::move(conversation)) {}

Target::Target(std::variant<DefaultConversation,
                            NewConversation,
                            ConversationId,
                            InstanceId> conversation)
    : conversation(std::move(conversation)) {}

TabSharingOptions::TabSharingOptions()
    : pin_trigger(GlicPinTrigger::kUnknown) {}
TabSharingOptions::TabSharingOptions(std::vector<tabs::TabHandle> tabs_to_pin,
                                     GlicPinTrigger pin_trigger)
    : tabs_to_pin(std::move(tabs_to_pin)), pin_trigger(pin_trigger) {}
TabSharingOptions::TabSharingOptions(TabSharingOptions&&) = default;
TabSharingOptions& TabSharingOptions::operator=(TabSharingOptions&&) = default;
TabSharingOptions::~TabSharingOptions() = default;

GlicInvokeOptions::GlicInvokeOptions(
    glic::mojom::InvocationSource invocation_source)
    : source_or_payload(invocation_source) {}

GlicInvokeOptions::GlicInvokeOptions(
    Target target,
    glic::mojom::InvocationSource invocation_source)
    : source_or_payload(invocation_source), target(std::move(target)) {}

GlicInvokeOptions::GlicInvokeOptions(glic::mojom::InvocationPayloadPtr payload)
    : source_or_payload(std::move(payload)) {}

GlicInvokeOptions::GlicInvokeOptions(Target target,
                                     glic::mojom::InvocationPayloadPtr payload)
    : source_or_payload(std::move(payload)), target(std::move(target)) {}

glic::mojom::InvocationSource GlicInvokeOptions::GetInvocationSource() const {
  return std::visit(
      absl::Overload{
          [](glic::mojom::InvocationSource source) { return source; },
          [](const glic::mojom::InvocationPayloadPtr& payload) {
            if (payload->is_universal_cart()) {
              return glic::mojom::InvocationSource::kUniversalCart;
            }
            if (payload->is_skills_payload()) {
              return glic::mojom::InvocationSource::kSkills;
            }
            if (payload->is_experimental_triggering()) {
              return glic::mojom::InvocationSource::kExperimentalTriggering;
            }
            if (payload->is_capture_region()) {
              return glic::mojom::InvocationSource::kCaptureRegionHotkey;
            }
            NOTREACHED();
          }},
      source_or_payload);
}

bool GlicInvokeOptions::RequiresContextClipboardPolicyCheck() const {
  return additional_context.has_value() &&
         additional_context->policy_check == PolicyCheck::kClipboard;
}

bool GlicInvokeOptions::RequiresPromptClipboardPolicyCheck() const {
  if (!prompt_policy.has_value()) {
    return false;
  }
  CHECK(!prompts.empty(), base::NotFatalUntil::M163);
  return prompt_policy->policy_check == PolicyCheck::kClipboard &&
         !prompts.empty();
}

GlicInvokeOptions::~GlicInvokeOptions() = default;

GlicInvokeOptions::GlicInvokeOptions(GlicInvokeOptions&&) = default;

GlicInvokeOptions& GlicInvokeOptions::operator=(GlicInvokeOptions&&) = default;

void GlicInvokeOptions::SetOnErrorWithDiagnostics(
    base::PassKey<InvokeErrorDiagnosticsPasskeyProvider>,
    base::OnceCallback<void(GlicInvokeError, std::string)> callback) {
  on_error_with_diagnostics_ = std::move(callback);
}

base::OnceCallback<void(GlicInvokeError, std::string)>
GlicInvokeOptions::TakeOnErrorWithDiagnostics(
    base::PassKey<InvokeErrorDiagnosticsPasskeyProvider>) {
  return std::move(on_error_with_diagnostics_);
}

GlicInvokeWithAutoSubmitOptions::GlicInvokeWithAutoSubmitOptions() = default;
GlicInvokeWithAutoSubmitOptions::~GlicInvokeWithAutoSubmitOptions() = default;
GlicInvokeWithAutoSubmitOptions::GlicInvokeWithAutoSubmitOptions(
    GlicInvokeWithAutoSubmitOptions&&) = default;
GlicInvokeWithAutoSubmitOptions& GlicInvokeWithAutoSubmitOptions::operator=(
    GlicInvokeWithAutoSubmitOptions&&) = default;

GlicInvocationHandle::GlicInvocationHandle() = default;
GlicInvocationHandle::GlicInvocationHandle(std::nullptr_t) {}
GlicInvocationHandle::GlicInvocationHandle(base::WeakPtr<GlicInstance> instance)
    : instance_(std::move(instance)) {}
GlicInvocationHandle::GlicInvocationHandle(
    base::WeakPtr<GlicInstance> instance,
    base::RepeatingClosure cancel_closure)
    : instance_(std::move(instance)),
      cancel_closure_(std::move(cancel_closure)) {}
GlicInvocationHandle::GlicInvocationHandle(const GlicInvocationHandle&) =
    default;
GlicInvocationHandle& GlicInvocationHandle::operator=(
    const GlicInvocationHandle&) = default;
GlicInvocationHandle::GlicInvocationHandle(GlicInvocationHandle&&) noexcept =
    default;
GlicInvocationHandle& GlicInvocationHandle::operator=(
    GlicInvocationHandle&&) noexcept = default;
GlicInvocationHandle::~GlicInvocationHandle() = default;

void GlicInvocationHandle::Cancel() {
  if (cancel_closure_) {
    std::move(cancel_closure_).Run();
  }
}

// LINT.IfChange(GlicInvokeErrorToString)
std::string_view GlicInvokeErrorToString(GlicInvokeError error) {
  switch (error) {
    case GlicInvokeError::kUnknown:
      return "Unknown error";
    case GlicInvokeError::kTimeout:
      return "Invocation timed out";
    case GlicInvokeError::kInvalidConversationId:
      return "Invalid conversation ID";
    case GlicInvokeError::kInvalidTab:
      return "Target tab was invalid";
    case GlicInvokeError::kTabClosed:
      return "Target tab was closed";
    case GlicInvokeError::kInvokeInProgress:
      return "Another invocation is already in progress";
    case GlicInvokeError::kInvalidConfiguration:
      return "Invalid configuration for invocation";
    case GlicInvokeError::kAdditionalContextSawNavigation:
      return "Navigation occurred while gathering additional context";
    case GlicInvokeError::kAdditionalContextFailedCopyPolicy:
      return "Additional context failed the copy policy check";
    case GlicInvokeError::kAdditionalContextFailedPastePolicy:
      return "Additional context failed the paste policy check";
    case GlicInvokeError::kAdditionalContextNoSourceFrame:
      return "No source frame for additional context";
    case GlicInvokeError::kAdditionalContextNoClientFrame:
      return "No client frame for additional context";
    case GlicInvokeError::kAdditionalContextNoClipboardMetadata:
      return "No clipboard metadata for additional context";
    case GlicInvokeError::kInstanceNotFound:
      return "Glic instance not found";
    case GlicInvokeError::kProfileNotEnabled:
      return "Glic is not enabled for the profile";
    case GlicInvokeError::kCancelled:
      return "Invocation was cancelled";
    case GlicInvokeError::kSuperseded:
      return "Invocation was superseded";
    case GlicInvokeError::kLiveModeActive:
      return "Glic instance is in live mode";
    case GlicInvokeError::kClientLoadError:
      return "Client load error";
    case GlicInvokeError::kInstanceDestroyedBlankInstanceClosed:
      return "Glic instance was destroyed: blank instance closed";
    case GlicInvokeError::kInstanceDestroyedUnbound:
      return "Glic instance was destroyed: unbound";
    case GlicInvokeError::kInstanceDestroyedArchived:
      return "Glic instance was destroyed: archived";
    case GlicInvokeError::kInstanceDestroyedSignedOut:
      return "Glic instance was destroyed: signed out";
    case GlicInvokeError::kInstanceDestroyedShutdown:
      return "Glic instance was destroyed: shutdown";
    case GlicInvokeError::kPanelClosed:
      return "Panel was closed before the client was ready";
    case GlicInvokeError::kSignInRequired:
      return "User did not sign in before the invocation timed out";
    case GlicInvokeError::kLockedFullscreen:
      return "Browser is in locked fullscreen mode";
    case GlicInvokeError::kInstanceHibernated:
      return "Glic instance was hibernated";
  }
  NOTREACHED();
}
// LINT.ThenChange(//chrome/browser/glic/public/glic_invoke_options.h:GlicInvokeError)

}  // namespace glic
