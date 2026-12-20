// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/haptics/haptics_controller.h"

#include <algorithm>

#include "base/notreached.h"
#include "services/network/public/mojom/permissions_policy/permissions_policy_feature.mojom-blink.h"
#include "third_party/blink/public/platform/browser_interface_broker_proxy.h"
#include "third_party/blink/public/platform/task_type.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/execution_context/security_context.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/navigator.h"
#include "third_party/blink/renderer/core/inspector/inspector_audits_issue.h"
#include "third_party/blink/renderer/platform/heap/visitor.h"

namespace blink {

namespace {

device::mojom::blink::HapticEffect ToMojoEffect(const V8HapticEffect& effect) {
  switch (effect.AsEnum()) {
    case V8HapticEffect::Enum::kHint:
      return device::mojom::blink::HapticEffect::kHint;
    case V8HapticEffect::Enum::kEdge:
      return device::mojom::blink::HapticEffect::kEdge;
    case V8HapticEffect::Enum::kTick:
      return device::mojom::blink::HapticEffect::kTick;
    case V8HapticEffect::Enum::kAlign:
      return device::mojom::blink::HapticEffect::kAlign;
    case V8HapticEffect::Enum::kSuccess:
      return device::mojom::blink::HapticEffect::kSuccess;
    case V8HapticEffect::Enum::kError:
      return device::mojom::blink::HapticEffect::kError;
  }
  NOTREACHED();
}

}  // namespace

// static
const char HapticsController::kSupplementName[] = "HapticsController";

// static
HapticsController& HapticsController::From(Navigator& navigator) {
  HapticsController* controller =
      Supplement<Navigator>::From<HapticsController>(navigator);
  if (!controller) {
    controller = MakeGarbageCollected<HapticsController>(navigator);
    ProvideTo(navigator, controller);
  }
  return *controller;
}

// static
void HapticsController::playHaptics(Navigator& navigator,
                                    V8HapticEffect effect,
                                    double intensity) {
  // There will be no window if it has been closed but a JavaScript reference to
  // `navigator` was retained in another window.
  LocalDOMWindow* window = navigator.DomWindow();
  if (!window) {
    return;
  }
  From(navigator).PlayHaptics(*window, effect, intensity);
}

HapticsController::HapticsController(Navigator& navigator)
    : Supplement<Navigator>(navigator),
      haptics_service_(navigator.DomWindow()) {}

void HapticsController::PlayHaptics(LocalDOMWindow& window,
                                    V8HapticEffect effect,
                                    double intensity) {
  LocalFrame* frame = window.GetFrame();
  if (!frame) {
    return;
  }
  Document* document = window.document();
  const bool did_document_change = document_ != document;
  if (did_document_change) {
    document_ = document;
    haptics_service_.reset();
  }
  // Keep standard policy violation reports to the first call per document.
  if (!window.IsFeatureEnabled(
          network::mojom::PermissionsPolicyFeature::kHaptics,
          did_document_change ? ReportOptions::kReportOnFailure
                              : ReportOptions::kDoNotReport,
          "Haptics is disabled by permissions policy.")) {
    AuditsIssue::ReportHapticsIssue(
        window, HapticsIssueReason::kPermissionsPolicyBlocked);
    return;
  }
  if (!frame->HasStickyUserActivation()) {
    AuditsIssue::ReportHapticsIssue(
        window, HapticsIssueReason::kUserActivationRequired);
    return;
  }
  if (!haptics_service_.is_bound()) {
    window.GetBrowserInterfaceBroker().GetInterface(
        haptics_service_.BindNewPipeAndPassReceiver(
            window.GetTaskRunner(TaskType::kMiscPlatformAPI)));
  }

  intensity = std::clamp(intensity, 0.0, 1.0);
  haptics_service_->PlayHaptics(ToMojoEffect(effect), intensity);
}

void HapticsController::Trace(Visitor* visitor) const {
  Supplement<Navigator>::Trace(visitor);
  visitor->Trace(document_);
  visitor->Trace(haptics_service_);
}

}  // namespace blink
