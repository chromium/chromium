// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/html/html_capability_element_base.h"

#include <stdint.h>

#include <algorithm>
#include <optional>

#include "base/functional/bind.h"
#include "base/memory/scoped_refptr.h"
#include "base/strings/string_split.h"
#include "services/network/public/mojom/permissions_policy/permissions_policy_feature.mojom-shared.h"
#include "third_party/blink/public/common/input/web_pointer_properties.h"
#include "third_party/blink/public/mojom/permissions/permission.mojom-blink.h"
#include "third_party/blink/public/strings/grit/blink_strings.h"
#include "third_party/blink/public/strings/grit/permission_element_strings.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_permission_state.h"
#include "third_party/blink/renderer/core/accessibility/ax_object_cache.h"
#include "third_party/blink/renderer/core/css/css_selector.h"
#include "third_party/blink/renderer/core/css/font_size_functions.h"
#include "third_party/blink/renderer/core/css/properties/css_property_instances.h"
#include "third_party/blink/renderer/core/css/properties/longhand.h"
#include "third_party/blink/renderer/core/css/properties/longhands.h"
#include "third_party/blink/renderer/core/css/resolver/style_resolver.h"
#include "third_party/blink/renderer/core/css/style_change_reason.h"
#include "third_party/blink/renderer/core/css/style_color.h"
#include "third_party/blink/renderer/core/dom/dom_exception.h"
#include "third_party/blink/renderer/core/dom/dom_node_ids.h"
#include "third_party/blink/renderer/core/dom/dom_token_list.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/dom/events/event.h"
#include "third_party/blink/renderer/core/dom/focus_params.h"
#include "third_party/blink/renderer/core/dom/node.h"
#include "third_party/blink/renderer/core/dom/shadow_root.h"
#include "third_party/blink/renderer/core/dom/space_split_string.h"
#include "third_party/blink/renderer/core/events/mouse_event.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/frame/csp/content_security_policy.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/local_frame_metrics_aggregator.h"
#include "third_party/blink/renderer/core/frame/visual_viewport.h"
#include "third_party/blink/renderer/core/frame/web_feature.h"
#include "third_party/blink/renderer/core/geometry/dom_rect.h"
#include "third_party/blink/renderer/core/html/html_div_element.h"
#include "third_party/blink/renderer/core/html/html_element.h"
#include "third_party/blink/renderer/core/html/html_permission_element_strings_map.h"
#include "third_party/blink/renderer/core/html/html_permission_element_utils.h"
#include "third_party/blink/renderer/core/html/html_slot_element.h"
#include "third_party/blink/renderer/core/html/html_span_element.h"
#include "third_party/blink/renderer/core/html/shadow/shadow_element_names.h"
#include "third_party/blink/renderer/core/html_names.h"
#include "third_party/blink/renderer/core/inspector/console_message.h"
#include "third_party/blink/renderer/core/intersection_observer/intersection_observer_entry.h"
#include "third_party/blink/renderer/core/page/page.h"
#include "third_party/blink/renderer/core/paint/paint_layer.h"
#include "third_party/blink/renderer/core/style/computed_style.h"
#include "third_party/blink/renderer/core/style/computed_style_base_constants.h"
#include "third_party/blink/renderer/platform/fonts/font_description.h"
#include "third_party/blink/renderer/platform/fonts/font_selection_types.h"
#include "third_party/blink/renderer/platform/geometry/calculation_expression_node.h"
#include "third_party/blink/renderer/platform/geometry/calculation_value.h"
#include "third_party/blink/renderer/platform/geometry/length.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "third_party/blink/renderer/platform/text/platform_locale.h"
#include "third_party/blink/renderer/platform/web_test_support.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"
#include "third_party/blink/renderer/platform/wtf/text/atomic_string.h"
#include "third_party/blink/renderer/platform/wtf/text/strcat.h"
#include "third_party/blink/renderer/platform/wtf/text/string_builder.h"
#include "third_party/blink/renderer/platform/wtf/text/string_utf8_adaptor.h"
#include "ui/gfx/color_utils.h"
#include "ui/gfx/geometry/rect_conversions.h"

namespace blink {

using mojom::blink::EmbeddedPermissionControlResult;
using mojom::blink::EmbeddedPermissionRequestDescriptor;
using mojom::blink::PermissionDescriptor;
using mojom::blink::PermissionDescriptorPtr;
using mojom::blink::PermissionName;
using mojom::blink::PermissionObserver;
using mojom::blink::PermissionService;
using MojoPermissionStatus = mojom::blink::PermissionStatus;
// A data structure that maps Permission element MessageIds to locale specific
// MessageIds.
// Key of the outer map: locale.
// Key of the inner map: The base MessageId (in english).
// Value of the outer map: The corresponding MessageId in the given locale.
using GeneratedMessagesMap = HashMap<String, HashMap<int, int>>;

namespace {

const base::TimeDelta kDefaultDisableTimeout = base::Milliseconds(500);
constexpr FontSelectionValue kMinimumFontWeight = FontSelectionValue(200);
constexpr float kMaximumWordSpacingToFontSizeRatio = 0.5;
constexpr float kMinimumAllowedContrast = 3.;
constexpr float kMaximumLetterSpacingToFontSizeRatio = 0.2;
constexpr float kMinimumLetterSpacingToFontSizeRatio = -0.05;
constexpr int kMarginVisibleContent = -4;
constexpr int kMaxLengthToFontSizeRatio = 3;
constexpr int kMinLengthToFontSizeRatio = 1;
constexpr int kMaxVerticalPaddingToFontSizeRatio = 1;
constexpr int kMaxHorizontalPaddingToFontSizeRatio = 5;
constexpr float kMaxBorderWidthToFontSizeRatio = 0.5;
constexpr float kIntersectionThreshold = 1.0f;

constexpr float kDefaultSmallFontSize = 13;     // Default 'small' font size.
constexpr float kDefaultXxxLargeFontSize = 48;  // Default 'xxxlarge' font size.

constexpr float kDefaultMaxPercentRadiusWidth = 25;
constexpr float kDefaultMaxPercentRadiusHeight = 50;

// These display styles are not allowed for permission elements as they can mess
// with the layout in unsupported ways. Additionally, all "table" styles are
// also not allowed.
constexpr EDisplay kInvalidDisplayStyles[] = {
    EDisplay::kContents,
    EDisplay::kInline,
    EDisplay::kListItem,
    EDisplay::kInlineListItem,
    EDisplay::kFlowRootListItem,
    EDisplay::kInlineFlowRootListItem,
    EDisplay::kRuby,
    EDisplay::kBlockRuby,
    EDisplay::kRubyText,
};

// Helper to get `PermissionsPolicyFeature` from permission name
network::mojom::PermissionsPolicyFeature
PermissionNameToPermissionsPolicyFeature(PermissionName permission_name) {
  switch (permission_name) {
    case PermissionName::AUDIO_CAPTURE:
      return network::mojom::PermissionsPolicyFeature::kMicrophone;
    case PermissionName::VIDEO_CAPTURE:
      return network::mojom::PermissionsPolicyFeature::kCamera;
    case PermissionName::GEOLOCATION:
      return network::mojom::PermissionsPolicyFeature::kGeolocation;
    case PermissionName::WEB_APP_INSTALLATION:
      return network::mojom::PermissionsPolicyFeature::kWebAppInstallation;
    default:
      NOTREACHED() << "Not supported permission " << permission_name;
  }
}

// Helper to translate permission names into strings, primarily used for logging
// console messages.
String PermissionNameToString(PermissionName permission_name) {
  switch (permission_name) {
    case PermissionName::GEOLOCATION:
      return "geolocation";
    case PermissionName::AUDIO_CAPTURE:
      return "audio_capture";
    case PermissionName::VIDEO_CAPTURE:
      return "video_capture";
    case PermissionName::WEB_APP_INSTALLATION:
      return "web_app_installation";
    default:
      NOTREACHED() << "Not supported permission " << permission_name;
  }
}

// Helper to translated permission statuses to strings.
V8PermissionState::Enum PermissionStatusToV8Enum(MojoPermissionStatus status) {
  switch (status) {
    case MojoPermissionStatus::GRANTED:
      return V8PermissionState::Enum::kGranted;
    case MojoPermissionStatus::ASK:
      return V8PermissionState::Enum::kPrompt;
    case MojoPermissionStatus::DENIED:
      return V8PermissionState::Enum::kDenied;
  }
  NOTREACHED();
}

float ContrastBetweenColorAndBackgroundColor(const ComputedStyle* style) {
  return color_utils::GetContrastRatio(
      style->VisitedDependentColor(GetCSSPropertyColor()).toSkColor4f(),
      style->VisitedDependentColor(GetCSSPropertyBackgroundColor())
          .toSkColor4f());
}

// Returns the minimum contrast between the background color and all four border
// colors.
float ContrastBetweenColorAndBorderColor(const ComputedStyle* style) {
  auto background_color =
      style->VisitedDependentColor(GetCSSPropertyBackgroundColor())
          .toSkColor4f();
  SkColor4f border_colors[] = {
      style->VisitedDependentColor(GetCSSPropertyBorderBottomColor())
          .toSkColor4f(),
      style->VisitedDependentColor(GetCSSPropertyBorderTopColor())
          .toSkColor4f(),
      style->VisitedDependentColor(GetCSSPropertyBorderLeftColor())
          .toSkColor4f(),
      style->VisitedDependentColor(GetCSSPropertyBorderRightColor())
          .toSkColor4f()};

  float min_contrast = SK_FloatInfinity;
  float contrast;
  for (const auto& border_color : border_colors) {
    contrast = color_utils::GetContrastRatio(border_color, background_color);
    if (min_contrast > contrast) {
      min_contrast = contrast;
    }
  }

  return min_contrast;
}

// Returns true if the 'color' or 'background-color' properties have the
// alphas set to anything else except fully opaque.
bool AreColorsNonOpaque(const ComputedStyle* style) {
  return style->VisitedDependentColor(GetCSSPropertyColor()).Alpha() != 1. ||
         style->VisitedDependentColor(GetCSSPropertyBackgroundColor())
                 .Alpha() != 1;
}

// Returns true if any border color has an alpha that is not fully opaque.
bool AreBorderColorsNonOpaque(const ComputedStyle* style) {
  return style->VisitedDependentColor(GetCSSPropertyBorderBottomColor())
                 .Alpha() != 1. ||
         style->VisitedDependentColor(GetCSSPropertyBorderTopColor()).Alpha() !=
             1. ||
         style->VisitedDependentColor(GetCSSPropertyBorderLeftColor())
                 .Alpha() != 1. ||
         style->VisitedDependentColor(GetCSSPropertyBorderRightColor())
                 .Alpha() != 1.;
}

bool IsBorderSufficientlyDistinctFromBackgroundColor(
    const ComputedStyle* style) {
  if (!style || !style->HasBorder()) {
    return false;
  }

  if (style->BorderBottomWidth() == 0 || style->BorderTopWidth() == 0 ||
      style->BorderLeftWidth() == 0 || style->BorderRightWidth() == 0) {
    return false;
  }

  if (AreBorderColorsNonOpaque(style)) {
    return false;
  }

  if (ContrastBetweenColorAndBorderColor(style) < kMinimumAllowedContrast) {
    return false;
  }

  return true;
}

}  // namespace

HTMLCapabilityElementBase::HTMLCapabilityElementBase(
    Document& document,
    const QualifiedName& tag_name)
    : HTMLElement(tag_name, document),
      permission_service_(document.GetExecutionContext()),
      embedded_permission_control_receiver_(this,
                                            document.GetExecutionContext()),
      disable_reason_expire_timer_(
          this,
          &HTMLCapabilityElementBase::DisableReasonExpireTimerFired) {
  CHECK(RuntimeEnabledFeatures::GeolocationElementEnabled(
            document.GetExecutionContext()) ||
        RuntimeEnabledFeatures::UserMediaElementEnabled(
            document.GetExecutionContext()) ||
        RuntimeEnabledFeatures::CameraAndMicrophoneElementsEnabled(
            document.GetExecutionContext()) ||
        RuntimeEnabledFeatures::InstallElementEnabled(
            document.GetExecutionContext()));
  SetHasCustomStyleCallbacks();
  EnsureUserAgentShadowRoot();
}

HTMLCapabilityElementBase::~HTMLCapabilityElementBase() = default;

const AtomicString& HTMLCapabilityElementBase::GetType() const {
  return type_.IsNull() ? g_empty_atom : type_;
}

String HTMLCapabilityElementBase::invalidReason() const {
  return clicking_enabled_state_.invalid_reason;
}

bool HTMLCapabilityElementBase::isValid() const {
  return clicking_enabled_state_.is_valid;
}

V8PermissionState HTMLCapabilityElementBase::initialPermissionStatus() const {
  return V8PermissionState(
      PermissionStatusToV8Enum(initial_aggregated_permission_status_.value_or(
          MojoPermissionStatus::ASK)));
}

V8PermissionState HTMLCapabilityElementBase::permissionStatus() const {
  return V8PermissionState(PermissionStatusToV8Enum(
      aggregated_permission_status_.value_or(MojoPermissionStatus::ASK)));
}

void HTMLCapabilityElementBase::Trace(Visitor* visitor) const {
  visitor->Trace(permission_service_);
  visitor->Trace(embedded_permission_control_receiver_);
  visitor->Trace(permission_container_);
  visitor->Trace(permission_text_span_);
  visitor->Trace(permission_internal_icon_);
  visitor->Trace(intersection_observer_);
  visitor->Trace(disable_reason_expire_timer_);
  HTMLElement::Trace(visitor);
}

void HTMLCapabilityElementBase::OnPermissionStatusInitialized(
    PermissionStatusMap initilized_map) {
  permission_status_map_ = std::move(initilized_map);
  HTMLCapabilityElementBase::UpdatePermissionStatusAndAppearance();
}

Node::InsertionNotificationRequest HTMLCapabilityElementBase::InsertedInto(
    ContainerNode& insertion_point) {
  HTMLElement::InsertedInto(insertion_point);
  MaybeRegisterCacheClient();
  return kInsertionDone;
}

void HTMLCapabilityElementBase::MaybeRegisterCacheClient() {
  if (!is_cache_registered_ && !permission_descriptors_.empty() &&
      GetExecutionContext()) {
    CachedPermissionStatus::From(GetExecutionContext())
        ->RegisterClient(this, permission_descriptors_);
    is_cache_registered_ = true;
  }
}

void HTMLCapabilityElementBase::AttachLayoutTree(AttachContext& context) {
  HTMLElement::AttachLayoutTree(context);
  if (fallback_mode_) {
    return;
  }
  DisableClickingTemporarily(DisableReason::kRecentlyAttachedToLayoutTree,
                             kDefaultDisableTimeout);
  CHECK(GetDocument().View());
  GetDocument().View()->RegisterForLifecycleNotifications(this);
  if (!intersection_observer_) {
    intersection_observer_ = IntersectionObserver::Create(
        GetDocument(),
        BindRepeating(&HTMLCapabilityElementBase::OnIntersectionChanged,
                      WrapWeakPersistent(this)),
        LocalFrameMetricsAggregator::kPermissionElementIntersectionObserver,
        IntersectionObserver::Params{
            .margin = {Length::Fixed(kMarginVisibleContent)},
            .margin_target = IntersectionObserver::kApplyMarginToTarget,
            .thresholds = {kIntersectionThreshold},
            .semantics = IntersectionObserver::kFractionOfTarget,
            .behavior = IntersectionObserver::kDeliverDuringPostLifecycleSteps,
            .delay = base::Milliseconds(100),
            .track_visibility = true,
            .expose_occluder_id = true,
        });

    intersection_observer_->observe(this);
  }
}

void HTMLCapabilityElementBase::DetachLayoutTree(DetachReason reason) {
  HTMLElement::DetachLayoutTree(reason);
  if (auto* view = GetDocument().View()) {
    view->UnregisterFromLifecycleNotifications(this);
  }
  if (reason == DetachReason::kRemove && intersection_observer_) {
    intersection_observer_->disconnect();
    intersection_observer_ = nullptr;
  }
}

void HTMLCapabilityElementBase::RemovedFrom(ContainerNode& insertion_point) {
  HTMLElement::RemovedFrom(insertion_point);
  permission_status_map_.clear();
  aggregated_permission_status_ = std::nullopt;
  if (disable_reason_expire_timer_.IsActive()) {
    disable_reason_expire_timer_.Stop();
  }
  intersection_rect_ = std::nullopt;
  if (is_cache_registered_) {
    if (ExecutionContext* context = GetExecutionContext()) {
      CachedPermissionStatus::From(context)->UnregisterClient(
          this, permission_descriptors_);
    }
    is_cache_registered_ = false;
  }
  EnsureUnregisterPageEmbeddedPermissionControl();
}

void HTMLCapabilityElementBase::Focus(const FocusParams& params) {
  // In fallback mode the permission element behaves like a regular element.
  if (fallback_mode_) {
    return HTMLElement::Focus(params);
  }
  // This will only apply to script-initiated focusing. Other focus types (like
  // accessibility focusing and manual user focus), will still be permitted as
  // usual. `FocusTrigger` (rather than `FocusType`) is used because internal
  // script-driven paths such as dialog.showModal() / popover autofocus reach
  // this with FocusType::kNone.
  if (params.focus_trigger == FocusTrigger::kScript &&
      !LocalFrame::HasTransientUserActivation(GetDocument().GetFrame())) {
    return;
  }

  HTMLElement::Focus(params);
}

FocusableState HTMLCapabilityElementBase::SupportsFocus(
    UpdateBehavior update_behavior) const {
  if (fallback_mode_) {
    return HTMLElement::SupportsFocus(update_behavior);
  }

  return FocusableState::kFocusable;
}

int HTMLCapabilityElementBase::DefaultTabIndex() const {
  // The permission element behaves similarly to a button and therefore is
  // focusable via keyboard by default.
  return 0;
}

CascadeFilter HTMLCapabilityElementBase::GetCascadeFilter() const {
  // Reject all properties for which 'kValidForPermissionElement' is false.
  return CascadeFilter(CSSProperty::kValidForPermissionElement);
}

bool HTMLCapabilityElementBase::CanGeneratePseudoElement(PseudoId id) const {
  switch (id) {
    case PseudoId::kPseudoIdAfter:
    case PseudoId::kPseudoIdBefore:
    case PseudoId::kPseudoIdMarker:
    case PseudoId::kPseudoIdCheckMark:
    case PseudoId::kPseudoIdPickerIcon:
    case PseudoId::kPseudoIdExpandIcon:
    case PseudoId::kPseudoIdInterestButton:
      return false;
    default:
      return HTMLElement::CanGeneratePseudoElement(id);
  }
}

bool HTMLCapabilityElementBase::IsRendered() const {
  if (GetComputedStyle() &&
      GetComputedStyle()->Visibility() == EVisibility::kVisible) {
    return true;
  }

  return false;
}

uint16_t HTMLCapabilityElementBase::GetTranslatedMessageID(
    uint16_t message_id,
    const AtomicString& language_string) {
  DCHECK(language_string.ContainsNoAsciiUpper());
  if (language_string.empty()) {
    return message_id;
  }

  StringUtf8Adaptor lang_adaptor(language_string);
  std::string_view lang_utf8 = lang_adaptor.AsStringView();
  if (auto mapped_id = GetPermissionElementMessageId(lang_utf8, message_id);
      mapped_id.has_value()) {
    return *mapped_id;
  }

  auto parts = base::SplitStringOnce(lang_utf8, '-');
  if (!parts) {
    return message_id;
  }
  // This is to support locales with unknown combination of languages and
  // countries. If the combination of language and country is not known,
  // the code will fallback to strings just from the language part of the
  // locale.
  // Eg: en-au is a unknown combination, in this case we will fall back to
  // en strings.
  return GetPermissionElementMessageId(parts->first, message_id)
      .value_or(message_id);
}

void HTMLCapabilityElementBase::UpdatePermissionStatusAndAppearance() {
  UpdatePermissionStatus();
  PseudoStateChanged(CSSSelector::kPseudoPermissionGranted);
  UpdateAppearance();
}

void HTMLCapabilityElementBase::SetPreciseLocation(bool is_precise_location) {
  if (is_precise_location_ == is_precise_location) {
    return;
  }
  DisableClickingTemporarily(DisableReason::kAttributeChanged,
                             kDefaultDisableTimeout);
  is_precise_location_ = is_precise_location;
  UpdateAppearance();
}

bool HTMLCapabilityElementBase::IsIconOnly() const {
  if (IsHTMLInstallElement() || IsHTMLUserMediaElement() ||
      !RuntimeEnabledFeatures::CapabilityElementIconOnlyModeEnabled(
          GetDocument().GetExecutionContext())) {
    return false;
  }
  return EqualIgnoringAsciiCase(FastGetAttribute(html_names::kDisplayhintAttr),
                                "icon-only") ||
         EqualIgnoringAsciiCase(FastGetAttribute(html_names::kDisplaymodeAttr),
                                "icon-only");
}

const String& HTMLCapabilityElementBase::AccessibleLabel() const {
  return accessible_label_;
}

void HTMLCapabilityElementBase::SetPermissionText(const String& text) {
  bool label_changed = accessible_label_ != text;
  accessible_label_ = text;
  String displayed_text = IsIconOnly() ? g_empty_string : text;
  if (permission_text_span_ &&
      permission_text_span_->textContent() != displayed_text) {
    permission_text_span_->setInnerText(displayed_text);
    label_changed = true;
  }
  if (label_changed) {
    if (AXObjectCache* cache = GetDocument().ExistingAXObjectCache()) {
      if (LayoutObject* layout_object = GetLayoutObject()) {
        cache->TextChanged(layout_object);
      } else {
        cache->MarkElementDirty(this);
      }
    }
  }
}

void HTMLCapabilityElementBase::UpdatePermissionStatus() {
  if (std::ranges::any_of(permission_status_map_, [](const auto& status) {
        return status.value == MojoPermissionStatus::DENIED;
      })) {
    aggregated_permission_status_ = MojoPermissionStatus::DENIED;
  } else if (std::ranges::any_of(
                 permission_status_map_, [](const auto& status) {
                   return status.value == MojoPermissionStatus::ASK;
                 })) {
    aggregated_permission_status_ = MojoPermissionStatus::ASK;
  } else {
    aggregated_permission_status_ = MojoPermissionStatus::GRANTED;
  }

  if (!initial_aggregated_permission_status_.has_value()) {
    initial_aggregated_permission_status_ = aggregated_permission_status_;
  }
}

// static
String HTMLCapabilityElementBase::DisableReasonToString(DisableReason reason) {
  switch (reason) {
    case DisableReason::kRecentlyAttachedToLayoutTree:
      return "being recently attached to layout tree";
    case DisableReason::kIntersectionWithViewportChanged:
      return "intersection with viewport changed";
    case DisableReason::kIntersectionVisibilityOutOfViewPortOrClipped:
      return "intersection out of viewport or clipped";
    case DisableReason::kIntersectionVisibilityOccludedOrDistorted:
      return "intersection occluded or distorted";
    case DisableReason::kInvalidStyle:
      return "invalid style";
    case DisableReason::kAttributeChanged:
      return "an attribute changed";
    case DisableReason::kUnknown:
      NOTREACHED();
  }
}

// static
UserInteractionDeniedReason
HTMLCapabilityElementBase::DisableReasonToUserInteractionDeniedReason(
    DisableReason reason) {
  switch (reason) {
    case DisableReason::kRecentlyAttachedToLayoutTree:
      return UserInteractionDeniedReason::kRecentlyAttachedToLayoutTree;
    case DisableReason::kIntersectionWithViewportChanged:
      return UserInteractionDeniedReason::kIntersectionWithViewportChanged;
    case DisableReason::kIntersectionVisibilityOutOfViewPortOrClipped:
      return UserInteractionDeniedReason::
          kIntersectionVisibilityOutOfViewPortOrClipped;
    case DisableReason::kIntersectionVisibilityOccludedOrDistorted:
      return UserInteractionDeniedReason::
          kIntersectionVisibilityOccludedOrDistorted;
    case DisableReason::kInvalidStyle:
      return UserInteractionDeniedReason::kInvalidStyle;
    case DisableReason::kAttributeChanged:
      return UserInteractionDeniedReason::kAttributeChanged;
    case DisableReason::kUnknown:
      NOTREACHED();
  }
}

// static
AtomicString HTMLCapabilityElementBase::DisableReasonToInvalidReasonString(
    DisableReason reason) {
  switch (reason) {
    case DisableReason::kRecentlyAttachedToLayoutTree:
      return AtomicString("recently_attached");
    case DisableReason::kIntersectionWithViewportChanged:
      return AtomicString("intersection_changed");
    case DisableReason::kIntersectionVisibilityOutOfViewPortOrClipped:
      return AtomicString("intersection_out_of_viewport_or_clipped");
    case DisableReason::kIntersectionVisibilityOccludedOrDistorted:
      return AtomicString("intersection_occluded_or_distorted");
    case DisableReason::kInvalidStyle:
      return AtomicString("style_invalid");
    case DisableReason::kAttributeChanged:
      return AtomicString("attribute_changed");
    case DisableReason::kUnknown:
      NOTREACHED();
  }
}

PermissionService* HTMLCapabilityElementBase::GetPermissionService() {
  if (!permission_service_.is_bound()) {
    GetExecutionContext()->GetBrowserInterfaceBroker().GetInterface(
        permission_service_.BindNewPipeAndPassReceiver(GetTaskRunner()));
    permission_service_.set_disconnect_handler(BindOnce(
        &HTMLCapabilityElementBase::OnPermissionServiceConnectionFailed,
        WrapWeakPersistent(this)));
  }

  return permission_service_.get();
}

void HTMLCapabilityElementBase::OnPermissionServiceConnectionFailed() {
  permission_service_.reset();
}

bool HTMLCapabilityElementBase::MaybeRegisterPageEmbeddedPermissionControl() {
  if (embedded_permission_control_receiver_.is_bound()) {
    return true;
  }

  if (permission_descriptors_.empty()) {
    return false;
  }

  LocalFrame* frame = GetDocument().GetFrame();
  if (!frame) {
    return false;
  }

  if (frame->IsInFencedFrameTree()) {
    AuditsIssue::ReportPermissionElementIssue(
        GetExecutionContext(), GetDomNodeId(),
        protocol::Audits::PermissionElementIssueTypeEnum::FencedFrameDisallowed,
        GetType(), /*is_warning=*/false);
    return false;
  }

  if (frame->IsCrossOriginToOutermostMainFrame() &&
      !GetExecutionContext()
           ->GetContentSecurityPolicy()
           ->HasEnforceFrameAncestorsDirectives()) {
    AuditsIssue::ReportPermissionElementIssue(
        GetExecutionContext(), GetDomNodeId(),
        protocol::Audits::PermissionElementIssueTypeEnum::
            CspFrameAncestorsMissing,
        GetType(), /*is_warning=*/false);
    return false;
  }

  // TODO(crbug.com/493534965): Evaluate sandbox restrictions. In the meantime,
  // disallow in sandboxed documents. If we
  // continue to block it in all subframes, we should likely create a new issue
  // type.
  if (HasTagName(html_names::kInstallTag) &&
      GetExecutionContext()->GetSandboxFlags() !=
          network::mojom::blink::WebSandboxFlags::kNone) {
    return false;
  }

  // TODO(crbug.com/490139152): Evaluate <install> support in subframes. If we
  // continue to block it in all subframes, we should likely create a new issue
  // type.
  if (HasTagName(html_names::kInstallTag) && !frame->IsMainFrame()) {
    return false;
  }

  for (const PermissionDescriptorPtr& descriptor : permission_descriptors_) {
    if (!GetExecutionContext()->IsFeatureEnabled(
            PermissionNameToPermissionsPolicyFeature(descriptor->name))) {
      AuditsIssue::ReportPermissionElementIssue(
          GetExecutionContext(), GetDomNodeId(),
          protocol::Audits::PermissionElementIssueTypeEnum::
              PermissionsPolicyBlocked,
          GetType(), /*is_warning=*/false,
          PermissionNameToString(descriptor->name));
      return false;
    }
  }

  if (!IsRendered()) {
    return false;
  }

  // `CreateEmbeddedPermissionRequestDescriptor()` computes `BoundsInWidget()`,
  // which forces a synchronous style and layout update. That update can
  // re-entrantly register this control, detach the frame, or change whether
  // the element is rendered, so re-verify these conditions afterwards.
  auto descriptor = CreateEmbeddedPermissionRequestDescriptor();
  if (embedded_permission_control_receiver_.is_bound()) {
    return true;
  }
  if (!GetDocument().GetFrame() || !IsRendered()) {
    return false;
  }

  mojo::PendingRemote<EmbeddedPermissionControlClient> client;
  embedded_permission_control_receiver_.Bind(
      client.InitWithNewPipeAndPassReceiver(), GetTaskRunner());
  CHECK(embedded_permission_control_receiver_.is_bound());
  GetPermissionService()->RegisterPageEmbeddedPermissionControl(
      mojo::Clone(permission_descriptors_), std::move(descriptor),
      std::move(client));
  return true;
}

void HTMLCapabilityElementBase::
    EnsureUnregisterPageEmbeddedPermissionControl() {
  if (embedded_permission_control_receiver_.is_bound()) {
    embedded_permission_control_receiver_.reset();
  }

  is_registered_in_browser_process_ = false;
}

void HTMLCapabilityElementBase::LangAttributeChanged() {
  UpdateAppearance();
  HTMLElement::LangAttributeChanged();
}

void HTMLCapabilityElementBase::ParseAttribute(
    const AttributeModificationParams& params) {
  MaybeRegisterPageEmbeddedPermissionControl();

  if (params.name == html_names::kPreciselocationAttr) {
    SetPreciseLocation(params.new_value != nullptr);
  } else if (params.name == html_names::kDisplayhintAttr ||
             params.name == html_names::kDisplaymodeAttr) {
    if (!IsHTMLInstallElement() && !IsHTMLUserMediaElement() &&
        RuntimeEnabledFeatures::CapabilityElementIconOnlyModeEnabled(
            GetDocument().GetExecutionContext()) &&
        EqualIgnoringAsciiCase(params.old_value, "icon-only") !=
            EqualIgnoringAsciiCase(params.new_value, "icon-only")) {
      UpdateAppearance();
    }
  }

  HTMLElement::ParseAttribute(params);
}

void HTMLCapabilityElementBase::DidAddUserAgentShadowRoot(ShadowRoot& root) {
  permission_container_ = MakeGarbageCollected<HTMLDivElement>(GetDocument());
  permission_container_->SetShadowPseudoId(
      shadow_element_names::kPseudoInternalPermissionContainer);
  root.AppendChild(permission_container_);
  permission_internal_icon_ =
      MakeGarbageCollected<HTMLPermissionIconElement>(GetDocument());
  permission_container_->AppendChild(permission_internal_icon_);
  permission_text_span_ = MakeGarbageCollected<HTMLSpanElement>(GetDocument());
  permission_text_span_->SetShadowPseudoId(
      shadow_element_names::kPseudoInternalPermissionTextSpan);
  permission_container_->AppendChild(permission_text_span_);
}

void HTMLCapabilityElementBase::AdjustStyle(ComputedStyleBuilder& builder) {
  HTMLElement::AdjustStyle(builder);

  // As the permission element's type is invalid the permission element starts
  // behaving as an HTMLUnknownElement.
  if (fallback_mode_) {
    return;
  }

  builder.SetOutlineOffset(std::max(0, builder.OutlineOffset()));

  // Check and modify (if needed) properties related to the font.
  std::optional<FontDescription> new_font_description;

  // Font weight has to be at least kMinimumFontWeight.
  if (builder.GetFontDescription().Weight() <= kMinimumFontWeight) {
    if (!new_font_description) {
      new_font_description = builder.GetFontDescription();
    }
    new_font_description->SetWeight(kMinimumFontWeight);
  }

  // Any other values other than 'italic' and 'normal' are reset to 'normal'.
  if (builder.GetFontDescription().Style() != kItalicSlopeValue &&
      builder.GetFontDescription().Style() != kNormalSlopeValue) {
    if (!new_font_description) {
      new_font_description = builder.GetFontDescription();
    }
    new_font_description->SetStyle(kNormalSlopeValue);
  }

  if (new_font_description) {
    builder.SetFontDescription(*new_font_description);
  }

  if (builder.GetFontDescription().WordSpacing() >
      kMaximumWordSpacingToFontSizeRatio * builder.FontSize()) {
    builder.SetWordSpacing(
        Length::Fixed(builder.FontSize() * kMaximumWordSpacingToFontSizeRatio));
  } else if (builder.GetFontDescription().WordSpacing() < 0) {
    builder.SetWordSpacing(Length::Fixed(0));
  }

  if (builder.GetFontDescription().LetterSpacing() >
      kMaximumLetterSpacingToFontSizeRatio * builder.FontSize()) {
    builder.SetLetterSpacing(Length::Fixed(
        builder.FontSize() * kMaximumLetterSpacingToFontSizeRatio));
  } else if (builder.GetFontDescription().LetterSpacing() <
             kMinimumLetterSpacingToFontSizeRatio * builder.FontSize()) {
    builder.SetLetterSpacing(Length::Fixed(
        builder.FontSize() * kMinimumLetterSpacingToFontSizeRatio));
  }

  builder.SetMinHeight(AdjustedBoundedLengthWrapper(
      builder.MinHeight(),
      /*lower_bound=*/builder.FontSize() * kMinLengthToFontSizeRatio,
      /*upper_bound=*/builder.FontSize() * kMaxLengthToFontSizeRatio,
      /*should_multiply_by_content_size=*/false));
  builder.SetMaxHeight(AdjustedBoundedLengthWrapper(
      builder.MaxHeight(),
      /*lower_bound=*/std::nullopt,
      /*upper_bound=*/builder.FontSize() * kMaxLengthToFontSizeRatio,
      /*should_multiply_by_content_size=*/false));

  builder.SetMinWidth(
      AdjustedBoundedLengthWrapper(builder.MinWidth(),
                                   /*lower_bound=*/kMinLengthToFontSizeRatio,
                                   /*upper_bound=*/kMaxLengthToFontSizeRatio,
                                   /*should_multiply_by_content_size=*/true));

  bool unlimited_width_allowed =
      IsBorderSufficientlyDistinctFromBackgroundColor(builder.CloneStyle());

  if (unlimited_width_allowed) {
    if (builder.PaddingRight().HasOnlyFixedAndPercent() &&
        !builder.PaddingRight().IsZero() &&
        builder.PaddingLeft() != builder.PaddingRight()) {
      AuditsIssue::ReportPermissionElementIssue(
          GetExecutionContext(), GetDomNodeId(),
          protocol::Audits::PermissionElementIssueTypeEnum::
              PaddingRightUnsupported,
          GetType(), /*is_warning=*/false);
    }
    builder.SetPaddingRight(builder.PaddingLeft());
  } else {
    builder.SetMaxWidth(AdjustedBoundedLengthWrapper(
        builder.MaxWidth(),
        /*lower_bound=*/std::nullopt, /*upper_bound=*/kMaxLengthToFontSizeRatio,
        /*should_multiply_by_content_size=*/true));

    // If width is set to auto and there is left padding specified, we will
    // respect the padding (up to a certain maximum), otherwise the padding has
    // no effect. We treat height and top/bottom padding similarly.
    if (builder.Width().IsAuto() &&
        builder.PaddingLeft().HasOnlyFixedAndPercent() &&
        !builder.PaddingLeft().IsZero()) {
      if (builder.PaddingRight().HasOnlyFixedAndPercent() &&
          !builder.PaddingRight().IsZero() &&
          builder.PaddingLeft() != builder.PaddingRight()) {
        AuditsIssue::ReportPermissionElementIssue(
            GetExecutionContext(), GetDomNodeId(),
            protocol::Audits::PermissionElementIssueTypeEnum::
                PaddingRightUnsupported,
            GetType(), /*is_warning=*/false);
      }

      builder.SetPaddingLeft(AdjustedBoundedLengthWrapper(
          builder.PaddingLeft(),
          /*lower_bound=*/std::nullopt,
          /*upper_bound=*/builder.FontSize() *
              kMaxHorizontalPaddingToFontSizeRatio,
          /*should_multiply_by_content_size=*/false));
      builder.SetPaddingRight(builder.PaddingLeft());
      builder.SetWidth(Length::FitContent());
    } else {
      builder.ResetPaddingLeft();
      builder.ResetPaddingRight();
    }
  }

  if (builder.Height().IsAuto() &&
      builder.PaddingTop().HasOnlyFixedAndPercent() &&
      !builder.PaddingTop().IsZero()) {
    if (builder.PaddingBottom().HasOnlyFixedAndPercent() &&
        !builder.PaddingBottom().IsZero() &&
        builder.PaddingTop() != builder.PaddingBottom()) {
      AuditsIssue::ReportPermissionElementIssue(
          GetExecutionContext(), GetDomNodeId(),
          protocol::Audits::PermissionElementIssueTypeEnum::
              PaddingBottomUnsupported,
          GetType(), /*is_warning=*/false);
    }
    builder.SetPaddingTop(AdjustedBoundedLengthWrapper(
        builder.PaddingTop(),
        /*lower_bound=*/std::nullopt,
        /*upper_bound=*/builder.FontSize() * kMaxVerticalPaddingToFontSizeRatio,
        /*should_multiply_by_content_size=*/false));
    builder.SetPaddingBottom(builder.PaddingTop());
    builder.SetHeight(Length::FitContent());
  } else {
    builder.ResetPaddingTop();
    builder.ResetPaddingBottom();
  }

  if (builder.BorderBottomWidth() >
      builder.FontSize() * kMaxBorderWidthToFontSizeRatio) {
    builder.SetBorderBottomWidth(builder.FontSize() *
                                 kMaxBorderWidthToFontSizeRatio);
  }
  if (builder.BorderTopWidth() >
      builder.FontSize() * kMaxBorderWidthToFontSizeRatio) {
    builder.SetBorderTopWidth(builder.FontSize() *
                              kMaxBorderWidthToFontSizeRatio);
  }
  if (builder.BorderLeftWidth() >
      builder.FontSize() * kMaxBorderWidthToFontSizeRatio) {
    builder.SetBorderLeftWidth(builder.FontSize() *
                               kMaxBorderWidthToFontSizeRatio);
  }
  if (builder.BorderRightWidth() >
      builder.FontSize() * kMaxBorderWidthToFontSizeRatio) {
    builder.SetBorderRightWidth(builder.FontSize() *
                                kMaxBorderWidthToFontSizeRatio);
  }

  // The radius is adjusted to be at most the hardcoded percentage.
  // However if all border radius are identical there is no need as it will
  // result in a "pill"-shape which is desired behavior. Applying these
  // restrictions would prevent this behavior.
  if (builder.BorderTopLeftRadius() != builder.BorderTopRightRadius() ||
      builder.BorderTopLeftRadius() != builder.BorderBottomLeftRadius() ||
      builder.BorderTopLeftRadius() != builder.BorderBottomRightRadius() ||
      builder.BorderTopLeftRadius().Height() !=
          builder.BorderTopLeftRadius().Width()) {
    builder.SetBorderTopLeftRadius(AdjustedPercentBoundedRadius(
        builder.BorderTopLeftRadius(), kDefaultMaxPercentRadiusWidth,
        kDefaultMaxPercentRadiusHeight));
    builder.SetBorderTopRightRadius(AdjustedPercentBoundedRadius(
        builder.BorderTopRightRadius(), kDefaultMaxPercentRadiusWidth,
        kDefaultMaxPercentRadiusHeight));
    builder.SetBorderBottomLeftRadius(AdjustedPercentBoundedRadius(
        builder.BorderBottomLeftRadius(), kDefaultMaxPercentRadiusWidth,
        kDefaultMaxPercentRadiusHeight));
    builder.SetBorderBottomRightRadius(AdjustedPercentBoundedRadius(
        builder.BorderBottomRightRadius(), kDefaultMaxPercentRadiusWidth,
        kDefaultMaxPercentRadiusHeight));
  }

  // The base `text-decoration` property must be reset for each `<permission>`
  // element. This prevents any `text-decoration` from a parent element from
  // being propagated to the `<permission>` element.
  builder.SetBaseTextDecorationData(nullptr);

  // Cursor only allows 'pointer' (default) and 'not-allowed'. No custom images.
  builder.ClearCursorList();
  if (builder.Cursor() != ECursor::kNotAllowed) {
    builder.SetCursor(ECursor::kPointer);
  }
  builder.SetCursorIsInherited(false);

  if (builder.BoxShadow()) {
    for (const auto& shadow : builder.BoxShadow()->Shadows()) {
      if (shadow.Style() == ShadowStyle::kInset) {
        AuditsIssue::ReportPermissionElementIssue(
            GetExecutionContext(), GetDomNodeId(),
            protocol::Audits::PermissionElementIssueTypeEnum::
                InsetBoxShadowUnsupported,
            GetType(), /*is_warning=*/false);
        builder.SetBoxShadow(Member<ShadowList>());
        break;
      }
    }
  }

  // These properties are not supported by the permission element. But since
  // they are inherited by default, they are passed through to the internal
  // permission text span, even if they're not on the list of allowed CSS
  // properties.
  // Reset them here to avoid any side effects.
  builder.ResetTextStrokeWidth();
  builder.ResetTextFillColor();
  builder.ResetTextStrokeColor();
  // TODO(crbug.com/560222073): Handle vertical writing mode properly.
  builder.ResetWritingMode();
  builder.ResetTextOrientation();
  builder.ResetTextCombine();
  builder.UpdateFontOrientation();

  // Reset inherited SVG marker properties so ancestors cannot attach arbitrary
  // <marker> graphics onto the internal permission icon's SVG path vertices.
  builder.SetMarkerStartResource(nullptr);
  builder.SetMarkerMidResource(nullptr);
  builder.SetMarkerEndResource(nullptr);

  // To prevent CSS :visited history leaks and ensure the button remains
  // fully legible and active in all states, we force the element to pretend
  // it is not inside a visited link. This automatically makes all
  // VisitedDependentColor() lookups fall back to the unvisited colors,
  // future-proofing against new CSS visited colors being added.
  builder.SetInsideLink(EInsideLink::kNotInsideLink);
}

void HTMLCapabilityElementBase::DidRecalcStyle(const StyleRecalcChange change) {
  HTMLElement::DidRecalcStyle(change);

  if (fallback_mode_) {
    return;
  }

  if (!IsStyleValid()) {
    DisableClickingIndefinitely(DisableReason::kInvalidStyle);
    return;
  }
  EnableClickingAfterDelay(DisableReason::kInvalidStyle,
                           kDefaultDisableTimeout);
  RefreshCachedIntersectionWithViewport();
}

bool HTMLCapabilityElementBase::HasBlockingPendingRequest() const {
  return pending_request_created_ &&
         base::TimeTicks::Now() - *pending_request_created_ <
             kDefaultDisableTimeout;
}

void HTMLCapabilityElementBase::HandleActivation(Event& event,
                                                 base::OnceClosure on_success) {
  event.SetDefaultHandled();
  if (event.IsFullyTrusted() ||
      RuntimeEnabledFeatures::BypassPepcSecurityForTestingEnabled() ||
      WebTestSupport::IsRunningWebTest()) {
    // TODO(crbug.com/352496162): After confirming all permission requests
    // eventually call |OnEmbeddedPermissionsDecided|, block multiple
    // permission requests when one is in progress, instead of temporairly
    // disallowing them.
    if (HasBlockingPendingRequest()) {
      AuditsIssue::ReportPermissionElementIssue(
          GetExecutionContext(), GetDomNodeId(),
          protocol::Audits::PermissionElementIssueTypeEnum::RequestInProgress,
          GetType(), /*is_warning=*/false);
      RecordPermissionElementUserInteractionAccepted(TagQName(), false);
      OnActivationFailed("A permission request is already in progress.");
      return;
    }

    // Flush style, layout, and pre-paint synchronously before checking
    // `IsRendered()` and `IsClickingEnabled()` so DOM, style, or layout
    // mutations performed by an earlier `click` event listener trigger
    // `DidFinishLayout()` / `RefreshCachedIntersectionWithViewport()` first.
    if (LocalFrameView* view = GetDocument().View()) {
      view->UpdateAllLifecyclePhasesExceptPaint(DocumentUpdateReason::kInput);
    }
    const bool can_activate =
        GetDocument().GetFrame() &&
        (IsRendered() ||
         RuntimeEnabledFeatures::BypassPepcSecurityForTestingEnabled());
    if (!can_activate) {
      return;
    }

    bool is_user_interaction_enabled = IsClickingEnabled();
    RecordPermissionElementUserInteractionAccepted(TagQName(),
                                                   is_user_interaction_enabled);
    if (is_user_interaction_enabled) {
      std::move(on_success).Run();
    } else {
      OnActivationFailed(GetActivationErrorMessage());
    }
  } else {
    // For automated testing purposes this behavior can be overridden by
    // adding '--enable-features=BypassPepcSecurityForTesting' to the
    // command line when launching the browser.
    AuditsIssue::ReportPermissionElementIssue(
        GetExecutionContext(), GetDomNodeId(),
        protocol::Audits::PermissionElementIssueTypeEnum::UntrustedEvent,
        GetType(), /*is_warning=*/false);
    RecordPermissionElementUserInteractionAccepted(TagQName(), false);

    RecordPermissionElementUserInteractionDeniedReason(
        TagQName(), UserInteractionDeniedReason::kUntrustedEvent);
    OnActivationFailed(
        "The permission element activation must be triggered by a user "
        "gesture.");
  }
}

String HTMLCapabilityElementBase::GetActivationErrorMessage() const {
  String error_message = "The permission element is disabled.";

  if (permission_descriptors_.empty()) {
    error_message = "The permission element is not fully initialized.";
  } else if (!is_registered_in_browser_process_) {
    error_message =
        "The permission element is not registered in the browser process.";
  } else if (!clicking_disabled_reasons_.empty()) {
    Vector<String> reasons;
    for (const auto& it : clicking_disabled_reasons_) {
      reasons.push_back(DisableReasonToString(it.key));
    }
    StringBuilder builder;
    builder.Append("The permission element is disabled due to: ");
    builder.AppendRange(reasons, ", ");
    builder.Append(".");
    error_message = builder.ReleaseString();
  }

  return error_message;
}

bool HTMLCapabilityElementBase::HasActivationBehavior() const {
  if (!RuntimeEnabledFeatures::CleanUpActivationBehaviorEnabled()) {
    return false;
  }
  return !fallback_mode_;
}

void HTMLCapabilityElementBase::RunActivationBehavior(
    Event& event,
    EventDispatchHandlingState* handling_state) {
  if (!RuntimeEnabledFeatures::CleanUpActivationBehaviorEnabled()) {
    HTMLElement::RunActivationBehavior(event, handling_state);
    return;
  }
  if (event.defaultPrevented() || event.DefaultHandled()) {
    return;
  }
  if (fallback_mode_) {
    HTMLElement::RunActivationBehavior(event, handling_state);
    return;
  }

  HandleActivation(
      event,
      blink::BindOnce(&HTMLCapabilityElementBase::RequestPageEmbededPermissions,
                      WrapWeakPersistent(this)));
}

void HTMLCapabilityElementBase::DefaultEventHandler(Event& event) {
  if (fallback_mode_) {
    HTMLElement::DefaultEventHandler(event);
    return;
  }

  if (!RuntimeEnabledFeatures::CleanUpActivationBehaviorEnabled() &&
      event.type() == event_type_names::kDOMActivate) {
    HandleActivation(
        event, blink::BindOnce(
                   &HTMLCapabilityElementBase::RequestPageEmbededPermissions,
                   WrapWeakPersistent(this)));
    return;
  }

  if (HandleKeyboardActivation(event)) {
    return;
  }

  HTMLElement::DefaultEventHandler(event);
}

void HTMLCapabilityElementBase::RequestPageEmbededPermissions() {
  CHECK_GT(permission_descriptors_.size(), 0U);
  CHECK_LE(permission_descriptors_.size(), 2U);
  pending_request_created_ = base::TimeTicks::Now();

  auto descriptor = CreateEmbeddedPermissionRequestDescriptor();
  if (!GetDocument().GetFrame() || !IsRendered()) {
    return;
  }

  GetPermissionService()->RequestPageEmbeddedPermission(
      mojo::Clone(permission_descriptors_), std::move(descriptor),
      BindOnce(&HTMLCapabilityElementBase::OnEmbeddedPermissionsDecided,
               WrapWeakPersistent(this)));
}

void HTMLCapabilityElementBase::OnPermissionStatusChange(
    PermissionName permission_name,
    MojoPermissionStatus status) {
  auto it = permission_status_map_.find(permission_name);
  CHECK(it != permission_status_map_.end());
  it->value = status;

  UpdatePermissionStatusAndAppearance();
}

void HTMLCapabilityElementBase::OnEmbeddedPermissionControlRegistered(
    bool allowed,
    const std::optional<Vector<MojoPermissionStatus>>& statuses) {
  if (!allowed) {
    AuditsIssue::ReportPermissionElementIssue(
        GetExecutionContext(), GetDomNodeId(),
        protocol::Audits::PermissionElementIssueTypeEnum::RegistrationFailed,
        GetType(), /*is_warning=*/false);
    return;
  }

  CHECK_GT(permission_descriptors_.size(), 0U);
  CHECK_LE(permission_descriptors_.size(), 2U);
  CHECK(statuses.has_value());
  CHECK_EQ(statuses->size(), permission_descriptors_.size());

  is_registered_in_browser_process_ = true;
  for (wtf_size_t i = 0; i < permission_descriptors_.size(); ++i) {
    auto status = (*statuses)[i];
    const auto& descriptor = permission_descriptors_[i];
    permission_status_map_.Set(descriptor->name, status);
  }

  UpdatePermissionStatusAndAppearance();
  MaybeDispatchValidationChangeEvent();
  RecordPermissionElementUseCounter(GetDocument(), TagQName());
}

void HTMLCapabilityElementBase::OnEmbeddedPermissionsDecided(
    EmbeddedPermissionControlResult result) {
  pending_request_created_ = std::nullopt;

  switch (result) {
    case EmbeddedPermissionControlResult::kDismissed:
      DispatchEvent(
          *Event::CreateCancelableBubble(event_type_names::kPromptdismiss));
      return;
    case EmbeddedPermissionControlResult::kGranted:
      aggregated_permission_status_ = MojoPermissionStatus::GRANTED;
      DispatchEvent(
          *Event::CreateCancelableBubble(event_type_names::kPromptaction));
      return;
    case EmbeddedPermissionControlResult::kDenied:
      DispatchEvent(
          *Event::CreateCancelableBubble(event_type_names::kPromptaction));
      return;
    case EmbeddedPermissionControlResult::kNotSupported:
      AuditsIssue::ReportPermissionElementIssue(
          GetExecutionContext(), GetDomNodeId(),
          protocol::Audits::PermissionElementIssueTypeEnum::TypeNotSupported,
          GetType(), /*is_warning=*/false);
      return;
    case EmbeddedPermissionControlResult::kResolvedNoUserGesture:
      return;
  }
  NOTREACHED();
}

void HTMLCapabilityElementBase::DisableReasonExpireTimerFired(
    TimerBase* timer) {
  EnableClicking(static_cast<DisableReasonExpireTimer*>(timer)->reason());
}

void HTMLCapabilityElementBase::MaybeDispatchValidationChangeEvent() {
  auto state = GetClickingEnabledState();
  if (clicking_enabled_state_ == state) {
    return;
  }

  // Always keep `clicking_enabled_state_` up-to-date
  clicking_enabled_state_ = state;
  EnqueueEvent(
      *Event::CreateCancelableBubble(event_type_names::kValidationstatuschange),
      TaskType::kDOMManipulation);
}

scoped_refptr<base::SingleThreadTaskRunner>
HTMLCapabilityElementBase::GetTaskRunner() {
  return GetDocument().GetTaskRunner(TaskType::kInternalDefault);
}

bool HTMLCapabilityElementBase::IsClickingEnabled() {
  if (permission_descriptors_.empty()) {
    AuditsIssue::ReportPermissionElementIssue(
        GetExecutionContext(), GetDomNodeId(),
        protocol::Audits::PermissionElementIssueTypeEnum::InvalidTypeActivation,
        GetType(), /*is_warning=*/false);

    RecordPermissionElementUserInteractionDeniedReason(
        TagQName(), UserInteractionDeniedReason::kInvalidType);
    return false;
  }

  ExecutionContext* execution_context = GetExecutionContext();
  if (!execution_context) {
    return false;
  }

  for (const PermissionDescriptorPtr& descriptor : permission_descriptors_) {
    if (!execution_context->IsFeatureEnabled(
            PermissionNameToPermissionsPolicyFeature(descriptor->name))) {
      AuditsIssue::ReportPermissionElementIssue(
          execution_context, GetDomNodeId(),
          protocol::Audits::PermissionElementIssueTypeEnum::
              PermissionsPolicyBlocked,
          GetType(), /*is_warning=*/false,
          PermissionNameToString(descriptor->name));
      RecordPermissionElementUserInteractionDeniedReason(
          TagQName(),
          UserInteractionDeniedReason::kFailedOrHasNotBeenRegistered);
      return false;
    }
  }

  // Do not check click-disabling reasons if the PEPC validation feature is
  // disabled. This should only occur in testing scenarios.
  if (RuntimeEnabledFeatures::BypassPepcSecurityForTestingEnabled()) {
    return true;
  }

  // TODO(crbug.com/493534965): Evaluate <install> support in sandboxed
  // contexts. For now, check this before `is_registered_in_browser_process_`
  // so we don't fall through to SecurityChecksFailed, which DevTools
  // maps to a misleading "quota exceeded" message.
  if (HasTagName(html_names::kInstallTag) &&
      GetExecutionContext()->GetSandboxFlags() !=
          network::mojom::blink::WebSandboxFlags::kNone) {
    RecordPermissionElementUserInteractionDeniedReason(
        TagQName(), UserInteractionDeniedReason::kFailedOrHasNotBeenRegistered);
    return false;
  }

  if (LocalFrame* frame = GetDocument().GetFrame()) {
    // TODO(crbug.com/490139152): Evaluate <install> support in subframes.
    // For now, check this before `is_registered_in_browser_process_`
    // so we don't fall through to SecurityChecksFailed, which DevTools
    // maps to a misleading "quota exceeded" message.
    if (HasTagName(html_names::kInstallTag) && !frame->IsMainFrame()) {
      RecordPermissionElementUserInteractionDeniedReason(
          TagQName(),
          UserInteractionDeniedReason::kFailedOrHasNotBeenRegistered);
      return false;
    }
  }

  if (!is_registered_in_browser_process_) {
    AuditsIssue::ReportPermissionElementIssue(
        GetExecutionContext(), GetDomNodeId(),
        protocol::Audits::PermissionElementIssueTypeEnum::SecurityChecksFailed,
        GetType(), /*is_warning=*/false);

    RecordPermissionElementUserInteractionDeniedReason(
        TagQName(), UserInteractionDeniedReason::kFailedOrHasNotBeenRegistered);
    return false;
  }

  // Remove expired reasons. If the remaining map is not empty, clicking is
  // disabled. Record and log all the remaining reasons in the map in this case.
  base::TimeTicks now = base::TimeTicks::Now();
  clicking_disabled_reasons_.erase_if(
      [&now](const auto& it) { return it.value < now; });

  for (const auto& it : clicking_disabled_reasons_) {
    ReportActivationDisabledAuditsIssue(it.key);

    RecordPermissionElementUserInteractionDeniedReason(
        TagQName(), DisableReasonToUserInteractionDeniedReason(it.key));
  }

  return clicking_disabled_reasons_.empty();
}

void HTMLCapabilityElementBase::DisableClickingIndefinitely(
    DisableReason reason) {
  clicking_disabled_reasons_.Set(reason, base::TimeTicks::Max());
  StopTimerDueToIndefiniteReason(reason);
  MaybeDispatchValidationChangeEvent();
}

void HTMLCapabilityElementBase::DisableClickingTemporarily(
    DisableReason reason,
    const base::TimeDelta& duration) {
  base::TimeTicks timeout_time = base::TimeTicks::Now() + duration;

  // If there is already an entry that expires later, keep the existing one.
  if (auto it = clicking_disabled_reasons_.find(reason);
      it != clicking_disabled_reasons_.end() && it->value > timeout_time) {
    return;
  }

  // An active timer indicates that the element is temporarily disabled with a
  // reason, which is the longest alive temporary reason in
  // `clicking_disabled_reasons_`. If the timer's next fire time is less than
  // the `timeout_time` (`NextFireInterval() < duration`), a new "longest alive
  // temporary reason" emerges and we need an adjustment to the timer.
  clicking_disabled_reasons_.Set(reason, timeout_time);
  if (!disable_reason_expire_timer_.IsActive() ||
      disable_reason_expire_timer_.NextFireInterval() < duration) {
    disable_reason_expire_timer_.StartOrRestartWithReason(reason, duration);
  }

  MaybeDispatchValidationChangeEvent();
}

void HTMLCapabilityElementBase::EnableClicking(DisableReason reason) {
  clicking_disabled_reasons_.erase(reason);
  RefreshDisableReasonsAndUpdateTimer();
}

void HTMLCapabilityElementBase::EnableClickingAfterDelay(
    DisableReason reason,
    const base::TimeDelta& delay) {
  if (clicking_disabled_reasons_.Contains(reason)) {
    clicking_disabled_reasons_.Set(reason, base::TimeTicks::Now() + delay);
    RefreshDisableReasonsAndUpdateTimer();
  }
}

HTMLCapabilityElementBase::ClickingEnabledState
HTMLCapabilityElementBase::GetClickingEnabledState() const {
  if (fallback_mode_) {
    return {false, AtomicString("type_invalid")};
  }

  if (LocalFrame* frame = GetDocument().GetFrame()) {
    if (frame->IsInFencedFrameTree()) {
      return {false, AtomicString("illegal_subframe")};
    }

    if (frame->IsCrossOriginToOutermostMainFrame() &&
        !GetExecutionContext()
             ->GetContentSecurityPolicy()
             ->HasEnforceFrameAncestorsDirectives()) {
      return {false, AtomicString("illegal_subframe")};
    }

    for (const PermissionDescriptorPtr& descriptor : permission_descriptors_) {
      if (!GetExecutionContext()->IsFeatureEnabled(
              PermissionNameToPermissionsPolicyFeature(descriptor->name))) {
        return {false, AtomicString("illegal_subframe")};
      }
    }

    // TODO(crbug.com/493534965): Evaluate <install> support in sandboxed
    // contexts.
    if (HasTagName(html_names::kInstallTag) &&
        GetExecutionContext()->GetSandboxFlags() !=
            network::mojom::blink::WebSandboxFlags::kNone) {
      return {false, AtomicString("illegal_sandbox")};
    }

    // TODO(crbug.com/490139152): Evaluate <install> support in subframes.
    if (HasTagName(html_names::kInstallTag) && !frame->IsMainFrame()) {
      return {false, AtomicString("illegal_subframe")};
    }
  }

  if (!is_registered_in_browser_process_) {
    return {false, AtomicString("unsuccessful_registration")};
  }

  if (RuntimeEnabledFeatures::BypassPepcSecurityForTestingEnabled()) {
    return {true, AtomicString()};
  }

  // If there's an "indefinitely disabling" for any reason, return that reason.
  // Otherwise, we will look into the reason of the current active timer.
  for (const auto& it : clicking_disabled_reasons_) {
    if (it.value == base::TimeTicks::Max()) {
      return {false, DisableReasonToInvalidReasonString(it.key)};
    }
  }

  if (disable_reason_expire_timer_.IsActive()) {
    return {false, DisableReasonToInvalidReasonString(
                       disable_reason_expire_timer_.reason())};
  }

  return {true, AtomicString()};
}

void HTMLCapabilityElementBase::RefreshDisableReasonsAndUpdateTimer() {
  base::TimeTicks now = base::TimeTicks::Now();
  clicking_disabled_reasons_.erase_if(
      [&now](const auto& it) { return it.value <= now; });

  base::TimeTicks max_time_ticks = base::TimeTicks::Min();
  DisableReason reason = DisableReason::kUnknown;
  for (const auto& it : clicking_disabled_reasons_) {
    if (it.value == base::TimeTicks::Max()) {
      StopTimerDueToIndefiniteReason(it.key);
      return;
    }

    if (it.value <= max_time_ticks) {
      continue;
    }

    max_time_ticks = it.value;
    reason = it.key;
  }
  // Restart the timer to match with  "longest alive, not indefinitely disabling
  // reason". That's the one has the max timeticks on
  // `clicking_disabled_reasons_`.
  if (max_time_ticks != base::TimeTicks::Min()) {
    disable_reason_expire_timer_.StartOrRestartWithReason(reason,
                                                          max_time_ticks - now);
  }

  MaybeDispatchValidationChangeEvent();
}

void HTMLCapabilityElementBase::OnIntersectionChanged(
    const HeapVector<Member<IntersectionObserverEntry>>& entries) {
  CHECK(!entries.empty());
  Member<IntersectionObserverEntry> latest_observation = entries.back();
  CHECK_EQ(this, latest_observation->target());
  IntersectionVisibility new_intersection_visibility =
      IntersectionVisibility::kFullyVisible;
  // `intersectionRatio` >= `kIntersectionThreshold` (1.0f) means the element is
  // fully visible on the viewport (vs `intersectionRatio` < 1.0f means its
  // bound is clipped by the viewport or styling effects). In this case, the
  // `isVisible` false means the element is occluded by something else or has
  // distorted visual effect applied.
  if (!latest_observation->isVisible()) {
    new_intersection_visibility =
        latest_observation->intersectionRatio() >= kIntersectionThreshold
            ? IntersectionVisibility::kOccludedOrDistorted
            : IntersectionVisibility::kOutOfViewportOrClipped;
  }

  if (intersection_visibility_ == new_intersection_visibility) {
    return;
  }

  intersection_visibility_ = new_intersection_visibility;
  occluder_node_id_ = kInvalidDOMNodeId;
  switch (intersection_visibility_) {
    case IntersectionVisibility::kFullyVisible: {
      std::optional<base::TimeDelta> recently_attached_timeout_remaining =
          GetRecentlyAttachedTimeoutRemaining();
      base::TimeDelta interval =
          recently_attached_timeout_remaining
              ? recently_attached_timeout_remaining.value()
              : kDefaultDisableTimeout;
      EnableClickingAfterDelay(
          DisableReason::kIntersectionVisibilityOccludedOrDistorted, interval);
      EnableClickingAfterDelay(
          DisableReason::kIntersectionVisibilityOutOfViewPortOrClipped,
          interval);
      break;
    }
    case IntersectionVisibility::kOccludedOrDistorted:
      occluder_node_id_ = latest_observation->GetGeometry().occluder_node_id();
      DisableClickingIndefinitely(
          DisableReason::kIntersectionVisibilityOccludedOrDistorted);
      break;
    case IntersectionVisibility::kOutOfViewportOrClipped:
      DisableClickingIndefinitely(
          DisableReason::kIntersectionVisibilityOutOfViewPortOrClipped);
      break;
  }
}

bool HTMLCapabilityElementBase::IsMaskedByAncestor() const {
  if (LayoutObject* layout_object = GetLayoutObject()) {
    for (PaintLayer* layer = layout_object->EnclosingLayer(); layer;
         layer = layer->Parent()) {
      if (layer->GetLayoutObject().HasMask()) {
        return true;
      }
    }
  }
  return false;
}

bool HTMLCapabilityElementBase::IsStyleValid() {
  if (IsMaskedByAncestor()) {
    return false;
  }

  const ComputedStyle* style = GetComputedStyle();

  // No computed style when using `display: none`.
  if (!style) {
    RecordPermissionElementInvalidStyleReason(
        TagQName(), InvalidStyleReason::kNoComputedStyle);
    return false;
  }

  if (std::ranges::contains(kInvalidDisplayStyles,
                            style->GetDisplayStyle().Display()) ||
      style->IsDisplayTableType()) {
    AuditsIssue::ReportPermissionElementIssue(
        GetExecutionContext(), GetDomNodeId(),
        protocol::Audits::PermissionElementIssueTypeEnum::InvalidDisplayStyle,
        GetType(), /*is_warning=*/true);
    RecordPermissionElementInvalidStyleReason(
        TagQName(), InvalidStyleReason::kInvalidDisplayProperty);
    return false;
  }

  if (AreColorsNonOpaque(style)) {
    AuditsIssue::ReportPermissionElementIssue(
        GetExecutionContext(), GetDomNodeId(),
        protocol::Audits::PermissionElementIssueTypeEnum::NonOpaqueColor,
        GetType(), /*is_warning=*/true);
    RecordPermissionElementInvalidStyleReason(
        TagQName(), InvalidStyleReason::kNonOpaqueColorOrBackgroundColor);
    return false;
  }

  if (ContrastBetweenColorAndBackgroundColor(style) < kMinimumAllowedContrast) {
    AuditsIssue::ReportPermissionElementIssue(
        GetExecutionContext(), GetDomNodeId(),
        protocol::Audits::PermissionElementIssueTypeEnum::LowContrast,
        GetType(), /*is_warning=*/true);
    RecordPermissionElementInvalidStyleReason(
        TagQName(), InvalidStyleReason::kLowConstrastColorAndBackgroundColor);
    return false;
  }

  // Compute the font size but reverse browser zoom as it should not affect font
  // size validation. The same font size value should always pass regardless of
  // what the user's browser zoom is or the device-level viewport zoom.
  //
  // However critically css zoom should still be part of the final computed font
  // size (as that is controlled by the site) so we cancel the css zoom factor
  // out of the layout zoom factor.

  float non_css_layout_zoom_factor =
      GetDocument().GetFrame()->LocalFrameRoot().LayoutZoomFactor() /
      GetDocument().GetFrame()->LocalFrameRoot().CssZoomFactor();

  float font_size_dip = style->ComputedFontSize() / non_css_layout_zoom_factor;

  bool is_font_monospace = style->GetFontDescription().IsMonospace();

  // The min size is what `font-size:small` looks like when rendered in the
  // document element of the local root frame, without any intervening
  // zoom factors applied.
  float min_font_size_dip = FontSizeFunctions::FontSizeForKeyword(
      &GetDocument(), FontSizeFunctions::KeywordSize(CSSValueID::kSmall),
      is_font_monospace);
  if (font_size_dip < std::min(min_font_size_dip, kDefaultSmallFontSize)) {
    AuditsIssue::ReportPermissionElementIssue(
        GetExecutionContext(), GetDomNodeId(),
        protocol::Audits::PermissionElementIssueTypeEnum::FontSizeTooSmall,
        GetType(), /*is_warning=*/true);
    RecordPermissionElementInvalidStyleReason(
        TagQName(), InvalidStyleReason::kTooSmallFontSize);
    return false;
  }

  // The max size is what `font-size:xxxlarge` looks like when rendered in the
  // document element of the local root frame, without any intervening
  // zoom factors applied.
  float max_font_size_dip = FontSizeFunctions::FontSizeForKeyword(
      &GetDocument(), FontSizeFunctions::KeywordSize(CSSValueID::kXxxLarge),
      is_font_monospace);
  if (font_size_dip > std::max(max_font_size_dip, kDefaultXxxLargeFontSize)) {
    AuditsIssue::ReportPermissionElementIssue(
        GetExecutionContext(), GetDomNodeId(),
        protocol::Audits::PermissionElementIssueTypeEnum::FontSizeTooLarge,
        GetType(), /*is_warning=*/true);
    RecordPermissionElementInvalidStyleReason(
        TagQName(), InvalidStyleReason::kTooLargeFontSize);
    return false;
  }

  return true;
}

Length HTMLCapabilityElementBase::AdjustedBoundedLengthWrapper(
    const Length& length,
    std::optional<float> lower_bound,
    std::optional<float> upper_bound,
    bool should_multiply_by_content_size) {
  CHECK(lower_bound.has_value() || upper_bound.has_value());
  bool is_content_or_stretch =
      length.HasContentOrIntrinsic() || length.HasStretch();
  if (is_content_or_stretch && !length_console_error_sent_) {
    length_console_error_sent_ = true;
    AuditsIssue::ReportPermissionElementIssue(
        GetExecutionContext(), GetDomNodeId(),
        protocol::Audits::PermissionElementIssueTypeEnum::InvalidSizeValue,
        GetType(), /*is_warning=*/true);
  }
  return HTMLPermissionElementUtils::AdjustedBoundedLength(
      length, lower_bound, upper_bound, should_multiply_by_content_size);
}

LengthSize HTMLCapabilityElementBase::AdjustedPercentBoundedRadius(
    const LengthSize& length_size,
    float width_percent_bound,
    float height_percent_bound) {
  LengthSize adjusted_length_size;

  auto* width_upper_bound_expr =
      MakeGarbageCollected<CalculationExpressionPixelsAndPercentNode>(
          PixelsAndPercent(0, width_percent_bound,
                           /*has_explicit_pixels=*/false,
                           /*has_explicit_percent=*/true));
  adjusted_length_size.SetWidth(Length(CalculationValue::CreateSimplified(
      HTMLPermissionElementUtils::BuildLengthBoundExpr(
          length_size.Width(), nullptr, width_upper_bound_expr),
      Length::ValueRange::kNonNegative)));

  auto* height_upper_bound_expr =
      MakeGarbageCollected<CalculationExpressionPixelsAndPercentNode>(
          PixelsAndPercent(0, height_percent_bound,
                           /*has_explicit_pixels=*/false,
                           /*has_explicit_percent=*/true));
  adjusted_length_size.SetHeight(Length(CalculationValue::CreateSimplified(
      HTMLPermissionElementUtils::BuildLengthBoundExpr(
          length_size.Height(), nullptr, height_upper_bound_expr),
      Length::ValueRange::kNonNegative)));

  return adjusted_length_size;
}

void HTMLCapabilityElementBase::DidFinishLayout() {
  // Runs after the layout phase of every lifecycle update beyond LayoutClean,
  // including those that only target PrePaintClean (e.g. for input hit-testing)
  // where DidFinishLifecycleUpdate is not dispatched.
  RefreshCachedIntersectionWithViewport();
}

void HTMLCapabilityElementBase::DidFinishLifecycleUpdate(
    const LocalFrameView& local_frame_view) {
  // Re-check after all lifecycle phases have completed, since the intersection
  // rect may also depend on state that changes after layout (e.g. scroll
  // offsets adjusted during pre-paint).
  RefreshCachedIntersectionWithViewport();

  if (IsRendered()) {
    MaybeRegisterPageEmbeddedPermissionControl();
  } else {
    EnsureUnregisterPageEmbeddedPermissionControl();
  }
}

gfx::Rect HTMLCapabilityElementBase::ComputeIntersectionRectWithViewport(
    const Page* page) {
  LayoutObject* layout_object = GetLayoutObject();
  if (!layout_object) {
    return gfx::Rect();
  }

  gfx::Rect viewport_in_root_frame =
      ToEnclosingRect(page->GetVisualViewport().VisibleRect());

  LayoutBox* layout_box = DynamicTo<LayoutBox>(layout_object);
  if (!layout_box) {
    return gfx::Rect();
  }

  PhysicalRect rect = layout_box->PhysicalBorderBoxRect();
  // `MapToVisualRectInAncestorSpace` with a null `ancestor` argument will
  // mutate `rect` to visible rect in the root frame's coordinate space.
  layout_object->MapToVisualRectInAncestorSpace(/*ancestor*/ nullptr, rect);
  return IntersectRects(viewport_in_root_frame, ToEnclosingRect(rect));
}

void HTMLCapabilityElementBase::RefreshCachedIntersectionWithViewport() {
  // This code monitors the stability of the HTMLCapabilityElementBase and
  // temporarily disables the element if it detects an unstable state.
  // "Unstable state" in this context occurs when the intersection rectangle
  // between the viewport and the element's layout box changes, indicating that
  // the element has been moved or resized.
  gfx::Rect intersection_rect =
      ComputeIntersectionRectWithViewport(GetDocument().GetPage());
  if (intersection_rect_.has_value() &&
      intersection_rect_.value() != intersection_rect) {
    DisableClickingTemporarily(DisableReason::kIntersectionWithViewportChanged,
                               kDefaultDisableTimeout);
  }
  intersection_rect_ = intersection_rect;
}

std::optional<base::TimeDelta>
HTMLCapabilityElementBase::GetRecentlyAttachedTimeoutRemaining() const {
  base::TimeTicks now = base::TimeTicks::Now();
  auto it = clicking_disabled_reasons_.find(
      DisableReason::kRecentlyAttachedToLayoutTree);
  if (it == clicking_disabled_reasons_.end() || it->value <= now) {
    return std::nullopt;
  }

  return it->value - now;
}

void HTMLCapabilityElementBase::EnableFallbackMode() {
  CHECK(!fallback_mode_);
  fallback_mode_ = true;
  if (intersection_observer_) {
    intersection_observer_->unobserve(this);
  }
  // Adding this slot element will make all children of the permission element
  // render, the permission element's built-in elements are removed at the same
  // time.
  UserAgentShadowRoot()->AppendChild(
      MakeGarbageCollected<HTMLSlotElement>(GetDocument()));
  UserAgentShadowRoot()->RemoveChild(permission_container_);
  MaybeDispatchValidationChangeEvent();
}

void HTMLCapabilityElementBase::ReportActivationDisabledAuditsIssue(
    DisableReason reason) {
  String disableReason = DisableReasonToString(reason);
  String occluderNodeInfo = String();
  String occluderParentNodeInfo = String();

  if (reason == DisableReason::kIntersectionVisibilityOccludedOrDistorted &&
      occluder_node_id_ != kInvalidDOMNodeId) {
    Node* node = DOMNodeIds::NodeForId(occluder_node_id_);
    if (node) {
      occluderNodeInfo = node->ToString();

      auto* element = DynamicTo<Element>(node);
      if (!element || (!element->HasID() && !element->HasClass())) {
        // Printing parent node might give some useful information if there's no
        // id or class attr.
        if (Node* parent = node->parentNode()) {
          occluderParentNodeInfo = parent->ToString();
        }
      }
    }
  }

  AuditsIssue::ReportPermissionElementIssue(
      GetExecutionContext(), GetDomNodeId(),
      protocol::Audits::PermissionElementIssueTypeEnum::ActivationDisabled,
      GetType(), /*is_warning=*/false, /*permissionName=*/String(),
      occluderNodeInfo, occluderParentNodeInfo, disableReason);
}

}  // namespace blink
