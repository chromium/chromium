// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_BASE_INTERACTION_ELEMENT_TRACKER_ANDROID_H_
#define UI_BASE_INTERACTION_ELEMENT_TRACKER_ANDROID_H_

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/component_export.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/types/pass_key.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/gfx/geometry/rect.h"

namespace base {
template <typename T>
class NoDestructor;
}

class ElementTrackerAndroidJniProxy;

namespace ui {

class TrackedElementAndroid;

namespace internal {

// API for communicating with the Java ElementTracker, but may be mocked for
// testing.
class COMPONENT_EXPORT(UI_BASE_INTERACTION) ElementTrackerAndroidProxy {
 public:
  ElementTrackerAndroidProxy();
  ElementTrackerAndroidProxy(const ElementTrackerAndroidProxy&) = delete;
  void operator=(const ElementTrackerAndroidProxy&) = delete;
  virtual ~ElementTrackerAndroidProxy();

  // Represents calls received from the Java ElementTracker, but can be stubbed
  // for tests.
  class COMPONENT_EXPORT(UI_BASE_INTERACTION) Delegate {
   public:
    // Called when an element is registered.
    virtual void OnElementRegistered(ui::ElementIdentifier native_identifier,
                                     std::string_view secondary_identifier,
                                     ui::ElementContext context,
                                     bool initially_visible) = 0;
    // Called when an element is unregistered.
    virtual void OnElementUnregistered(
        ui::ElementIdentifier native_identifier,
        std::string_view secondary_identifier) = 0;
    // Called when an element's visibility changes.
    virtual void OnElementVisibilityChanged(
        ui::ElementIdentifier native_identifier,
        std::string_view secondary_identifier,
        bool visible) = 0;
    // Called when an element is activated.
    virtual void OnElementActivated(ui::ElementIdentifier native_identifier,
                                    std::string_view secondary_identifier) = 0;
    // Called when a custom event is sent on an element.
    virtual void OnCustomEvent(ui::ElementIdentifier native_identifier,
                               std::string_view secondary_identifier,
                               ui::CustomElementEventType event) = 0;
  };

  // Gets the screen bounds for the specified element.
  virtual gfx::Rect GetScreenBounds(
      ui::ElementIdentifier native_identifier,
      std::string_view secondary_identifier) const = 0;

  // Returns the default context for testing.
  virtual ui::ElementContext GetDefaultContextForTesting() const = 0;

  // See `ElementTrackerAndroid::ForceElementVisibilityForTesting()`.
  [[nodiscard]] virtual base::ScopedClosureRunner
  ForceElementVisibilityForTesting(ui::ElementIdentifier id) = 0;

  // Simulates a click on the element with the given identifiers.
  // Returns true on success, false on failure.
  virtual bool ClickElementForTesting(
      ui::ElementIdentifier native_identifier,
      std::string_view secondary_identifier) = 0;

  void set_delegate(Delegate* delegate) {
    CHECK(!delegate || !delegate_);
    delegate_ = delegate;
  }
  Delegate* delegate() { return delegate_; }

 private:
  raw_ptr<Delegate> delegate_ = nullptr;
};

}  // namespace internal

// Owns tracked elements backed by Clank UI. Responsible for relaying events to
// `ElementTracker`. Most signals will come from across a JNI bridged managed by
// the proxy, except in tests.
class COMPONENT_EXPORT(UI_BASE_INTERACTION) ElementTrackerAndroid
    : public internal::ElementTrackerAndroidProxy::Delegate {
 public:
  // Gets the singleton instance.
  static ElementTrackerAndroid* GetInstance();

  // The following methods retrieve elements directly without having to retrieve
  // a TrackedElement from ElementTracker. Use if you know that the element(s)
  // in question are guaranteed to be Java, or if you need to find an element
  // that exists but is not visible.

  // Returns exactly one element with the given parameters. Will return null if
  // `require_visible` is true but the element is not visible.
  TrackedElementAndroid* GetUniqueElement(
      ui::ElementIdentifier id,
      ui::ElementContext context,
      std::optional<std::string> secondary_id,
      bool require_visible = false);

  // Returns the first element with `id` in `context`. If `require_visible`
  // is true, then only a visible element will be returned.
  TrackedElementAndroid* GetFirstMatchingElement(ui::ElementIdentifier id,
                                                 ui::ElementContext context,
                                                 bool require_visible = false);

  // Returns the first element with `id` in any context. If `require_visible`
  // is true, then only a visible element will be returned.
  TrackedElementAndroid* GetFirstMatchingElementInAnyContext(
      ui::ElementIdentifier id,
      bool require_visible = false);

  // Returns all elements with `id` in `context`. If `require_visible` is true,
  // then only visible elements will be returned.
  std::vector<TrackedElementAndroid*> GetAllMatchingElements(
      ui::ElementIdentifier id,
      ui::ElementContext context,
      bool require_visible = false);

  // Returns all elements with `id` in any context. If `require_visible` is
  // true, then only visible elements will be returned.
  std::vector<TrackedElementAndroid*> GetAllMatchingElementsInAnyContext(
      ui::ElementIdentifier id,
      bool require_visible = false);

  // Handle to hold when overriding the proxy for testing; see
  // `SetProxyForTesting()`.
  using ScopedDelegateHandle = base::ScopedClosureRunner;

  // Sets the proxy to use in tests, since the proxy will never be created
  // otherwise. On reset, clears out the proxy and all existing elements.
  [[nodiscard]] ScopedDelegateHandle SetProxyForTesting(
      internal::ElementTrackerAndroidProxy& proxy);

  // For the purpose of testing on different form factors with different
  // visibility rules, allows certain core tests where elements exist but are
  // hidden by default to run anyway. USE SPARINGLY AND ONLY WHEN ABSOLUTELY
  // NECESSARY.
  [[nodiscard]] base::ScopedClosureRunner ForceElementVisibilityForTesting(
      ui::ElementIdentifier id);

  // Called by the JNI proxy when it's instantiated to install itself.
  // No proxy should be already set.
  void InstallProxy(base::PassKey<ElementTrackerAndroidJniProxy>,
                    internal::ElementTrackerAndroidProxy* proxy);

  // Returns the default context for testing purposes.
  ui::ElementContext GetDefaultContextForTesting() const;

  // Simulates a click on the element.
  bool ClickElementForTesting(TrackedElementAndroid* el);

 private:
  friend class TrackedElementAndroid;
  friend class base::NoDestructor<ElementTrackerAndroid>;
  struct ElementDataAndroid;

  // The tracker is a singleton and is not created by other code.
  ElementTrackerAndroid();
  ~ElementTrackerAndroid();

  // ElementTrackerAndroidProxy::Delegate:
  void OnElementRegistered(ui::ElementIdentifier native_identifier,
                           std::string_view secondary_identifier,
                           ui::ElementContext context,
                           bool initially_visible) override;
  void OnElementUnregistered(ui::ElementIdentifier native_identifier,
                             std::string_view secondary_identifier) override;
  void OnElementVisibilityChanged(ui::ElementIdentifier native_identifier,
                                  std::string_view secondary_identifier,
                                  bool visible) override;
  void OnElementActivated(ui::ElementIdentifier native_identifier,
                          std::string_view secondary_identifier) override;
  void OnCustomEvent(ui::ElementIdentifier native_identifier,
                     std::string_view secondary_identifier,
                     ui::CustomElementEventType event) override;

  // Gets or creates a data block for elements with `native_identifier`.
  ElementDataAndroid& GetOrCreateData(ui::ElementIdentifier native_identifier);

  // Retrieves the element with the given identifiers, or null if not found.
  TrackedElementAndroid* GetElement(ui::ElementIdentifier native_identifier,
                                    std::string_view secondary_identifier);

  // Uses the proxy to retrieve bounds for the specified element.
  gfx::Rect GetScreenBounds(ui::ElementIdentifier native_identifier,
                            std::string_view secondary_identifier) const;

  // The current proxy. A proxy will be installed when the JNI bridge receives a
  // message for the first time, or when it is mocked for testing via
  // `SetProxyForTesting()`.
  raw_ptr<internal::ElementTrackerAndroidProxy> proxy_ = nullptr;

  // Lookup for elements; all known elements should be findable here.
  //
  // This is a relatively naive and inefficient lookup system, and could be
  // replaced by something more sophisticated later.
  std::map<ui::ElementIdentifier, ElementDataAndroid> element_data_;
};

}  // namespace ui

#endif  // UI_BASE_INTERACTION_ELEMENT_TRACKER_ANDROID_H_
