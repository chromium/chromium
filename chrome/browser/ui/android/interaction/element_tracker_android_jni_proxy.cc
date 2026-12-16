// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/android/interaction/element_tracker_android_jni_proxy.h"

#include <array>
#include <cstdint>
#include <string>
#include <string_view>

#include "base/android/jni_android.h"
#include "base/android/jni_string.h"
#include "base/check.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/no_destructor.h"
#include "base/types/pass_key.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/interaction/element_tracker_android.h"
#include "ui/gfx/android/rect_jni_conversion.h"
#include "ui/gfx/geometry/rect.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/ui/android/interaction/jni/ElementTrackerProxy_jni.h"

namespace {

// This populates the internal name cache providing string -> identifier
// lookups. Failure to register an identifier or event here will cause an
// attempt to send an event about that identifier or event to crash.
void RegisterKnownIdentifiersAndEvents() {
  // TODO(https://crbug.com/596942429): Create a single file which gets
  // processed to create both Java-side and C++-side tokens for this list, so
  // these don't need to be declared in two places.
  static constexpr auto kKnownElementIds = std::to_array<ui::ElementIdentifier>(
      {kBrowserViewElementId, kLocationBarElementId,
       kToolbarAppMenuButtonElementId, kToolbarBackButtonElementId,
       kToolbarForwardButtonElementId, kToolbarHomeButtonElementId});
  static constexpr auto kKnownEvents =
      std::to_array<ui::CustomElementEventType>({kBrowserThemeChangedEventId});
  for (const auto id : kKnownElementIds) {
    id.GetName();
  }
  for (const auto event : kKnownEvents) {
    event.GetName();
  }
}

ElementTrackerAndroidJniProxy& GetInstance() {
  static base::NoDestructor<ElementTrackerAndroidJniProxy> proxy;
  return *proxy;
}

ui::ElementIdentifier DecodeId(const std::string& id) {
  auto result = ui::ElementIdentifier::FromName(id.c_str());
  CHECK(result) << "Invalid element identifier \"" << id
                << "\" - did you forget to register it in "
                   "RegisterKnownIdentifiersAndEvents()?";
  return result;
}

ui::CustomElementEventType DecodeEvent(const std::string& event) {
  auto result = ui::CustomElementEventType::FromName(event.c_str());
  CHECK(result) << "Invalid custom event name \"" << event
                << "\" - did you forget to register it in "
                   "RegisterKnownIdentifiersAndEvents()?";
  return result;
}

}  // namespace

ElementTrackerAndroidJniProxy::ElementTrackerAndroidJniProxy() {
  RegisterKnownIdentifiersAndEvents();
  ui::ElementTrackerAndroid::GetInstance()->InstallProxy(
      base::PassKey<ElementTrackerAndroidJniProxy>(), this);
}

ElementTrackerAndroidJniProxy::~ElementTrackerAndroidJniProxy() = default;

gfx::Rect ElementTrackerAndroidJniProxy::GetScreenBounds(
    ui::ElementIdentifier native_identifier,
    std::string_view secondary_identifier) const {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  return ui::Java_ElementTrackerProxy_getElementBoundsInScreen(
      env, native_identifier.GetName(), secondary_identifier);
}

base::ScopedClosureRunner
ElementTrackerAndroidJniProxy::ForceElementVisibilityForTesting(
    ui::ElementIdentifier id) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  ui::Java_ElementTrackerProxy_setForceElementVisibilityForTesting(  // IN-TEST
      env, id.GetName(), true);
  return base::ScopedClosureRunner(base::BindOnce(
      [](ui::ElementIdentifier id) {
        JNIEnv* env = jni_zero::AttachCurrentThread();
        ui::Java_ElementTrackerProxy_setForceElementVisibilityForTesting(  // IN-TEST
            env, id.GetName(), false);
      },
      id));
}

bool ElementTrackerAndroidJniProxy::ClickElementForTesting(
    ui::ElementIdentifier native_identifier,
    std::string_view secondary_identifier) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  return ui::Java_ElementTrackerProxy_clickElementForTesting(  // IN-TEST
      env, native_identifier.GetName(), secondary_identifier);
}

namespace ui {

namespace internal {

class ElementTrackerJniContextFactory {
 public:
  ElementTrackerJniContextFactory() = delete;

  static ElementContext MakeContext(const void* context) {
    return ElementContext(context,
                          base::PassKey<ElementTrackerJniContextFactory>());
  }
};

}  // namespace internal

static void JNI_ElementTrackerProxy_Init() {
  GetInstance();
}

static void JNI_ElementTrackerProxy_OnTrackedElementRegistered(
    const std::string& native_identifier,
    const std::string& secondary_identifier,
    intptr_t context,
    bool initially_visible) {
  auto& proxy = GetInstance();
  proxy.delegate()->OnElementRegistered(
      DecodeId(native_identifier), secondary_identifier,
      internal::ElementTrackerJniContextFactory::MakeContext(
          reinterpret_cast<const void*>(context)),
      initially_visible);
}

static void JNI_ElementTrackerProxy_OnTrackedElementUnregistered(
    const std::string& native_identifier,
    const std::string& secondary_identifier) {
  auto& proxy = GetInstance();
  proxy.delegate()->OnElementUnregistered(DecodeId(native_identifier),
                                          secondary_identifier);
}

static void JNI_ElementTrackerProxy_OnTrackedElementVisibilityChanged(
    const std::string& native_identifier,
    const std::string& secondary_identifier,
    bool visible) {
  auto& proxy = GetInstance();
  proxy.delegate()->OnElementVisibilityChanged(DecodeId(native_identifier),
                                               secondary_identifier, visible);
}

static void JNI_ElementTrackerProxy_OnTrackedElementActivated(
    const std::string& native_identifier,
    const std::string& secondary_identifier) {
  auto& proxy = GetInstance();
  proxy.delegate()->OnElementActivated(DecodeId(native_identifier),
                                       secondary_identifier);
}

static void JNI_ElementTrackerProxy_OnTrackedElementCustomEvent(
    const std::string& native_identifier,
    const std::string& secondary_identifier,
    const std::string& event) {
  auto& proxy = GetInstance();
  proxy.delegate()->OnCustomEvent(DecodeId(native_identifier),
                                  secondary_identifier, DecodeEvent(event));
}

}  // namespace ui

DEFINE_JNI(ElementTrackerProxy)
