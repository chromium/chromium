// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_TEST_SUPPORT_GLIC_TEST_UTIL_H_
#define CHROME_BROWSER_GLIC_TEST_SUPPORT_GLIC_TEST_UTIL_H_

#include <memory>
#include <sstream>
#include <string_view>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/test/test_future.h"
#include "chrome/browser/glic/public/glic_instance.h"
#include "chrome/browser/glic/test_support/test_result.h"
#include "components/tabs/public/tab_interface.h"
#include "ui/base/interaction/element_identifier.h"

class AccountCapabilitiesTestMutator;
class BrowserWindowInterface;
class Profile;

namespace base {
class DictValue;
}  // namespace base

namespace content {
class RenderFrameHost;
}  // namespace content

namespace glic {

namespace prefs {
enum class FreStatus;
}  // namespace prefs

class GlicClientConnectionObserverImpl;

// Queues events, and allows waiting on them.
template <typename T>
class EventWaiter {
 public:
  EventWaiter() : future_(base::test::TestFutureMode::kQueue) {}
  ~EventWaiter() { Clear(); }

  // Add an event.
  void AddEvent(T event) { future_.SetValue(std::move(event)); }

  // Wait until the predicate is true for one of the events.
  // Consume all events passed to the predicate.
  [[nodiscard]] TestResult<> WaitUntil(
      base::RepeatingCallback<bool(const T&)> predicate) {
    rejected_events_.clear();
    while (true) {
      // Wait until there is a value or a timeout.
      if (!future_.IsReady() && !future_.Wait()) {
        break;
      }
      T event = future_.Take();
      if (predicate.Run(event)) {
        future_.Clear();
        return base::ok();
      }
      rejected_events_.push_back(std::move(event));
    }

    std::stringstream ss;
    ss << "Predicate not matched. Saw values: {";
    for (const auto& value : rejected_events_) {
      ss << value << ", ";
    }
    ss << "}";
    return base::unexpected(ss.str());
  }

  [[nodiscard]] TestResult<> WaitUntilEqual(const T& expected) {
    return WaitUntil(base::BindRepeating(
        [](const T& expected, const T& event) { return event == expected; },
        expected));
  }

  // Clear all buffered events.
  void Clear() {
    future_.Clear();
    rejected_events_.clear();
  }

 private:
  base::test::TestFuture<T> future_;
  std::vector<T> rejected_events_;
};

// Begins listening to client connection events for a glic instance at
// construction, and allows the test to wait for client connection and
// disconnection.
class GlicClientConnectionObserver {
 public:
  explicit GlicClientConnectionObserver(GlicInstance*);
  ~GlicClientConnectionObserver();

  // Waits until the client is connected, discarding all events to that point.
  // Calling this twice, for example, would assert that the client was connected
  // at least two times.
  [[nodiscard]] TestResult<> WaitForConnected();
  // Waits until the client is disconnected, discarding all events to that
  // point.
  [[nodiscard]] TestResult<> WaitForDisconnected();
  // Clears all events received.
  void Clear();

 private:
  void Notify(bool is_connected);
  friend class GlicClientConnectionObserverImpl;

  std::unique_ptr<GlicClientConnectionObserverImpl> impl_;
  EventWaiter<bool> waiter_;
};

// Returns the only glic instance for the given profile, or nullptr if none is
// found. CHECK fails if there is ever more than one.
GlicInstance* GetOnlyGlicInstance(Profile* profile);

// Returns the glic instance bound to the given tab, or nullptr if none is
// found.
GlicInstance* GetInstanceForTab(Profile* profile, tabs::TabInterface* tab);

// Returns the glic instance with the given id, or nullptr if none is found.
GlicInstance* GetInstanceById(Profile* profile, InstanceId id);

// Signs in a primary account, accepts the FRE, and enables the relevant
// capability for that profile. browser_tests and interactive_ui_tests should
// use GlicTestEnvironment. These methods are for unit_tests.
void ForceSigninAndGlicCapability(Profile* profile,
                                  std::string_view hosted_domain = "");
void SigninWithPrimaryAccount(Profile* profile,
                              std::string_view hosted_domain = "");
void SetGlicCapability(Profile* profile, bool enabled);
void SetGlicCapability(AccountCapabilitiesTestMutator& mutator, bool enabled);
void SetFRECompletion(Profile* profile, prefs::FreStatus fre_status);

// Helper to temporarily override the Glic capability for a profile during a
// test, and restore the original capability upon destruction.
class ScopedGlicCapability {
 public:
  ScopedGlicCapability(Profile* profile, bool enabled);
  ~ScopedGlicCapability();

 private:
  raw_ptr<Profile> profile_;
  bool original_enabled_;
};

void InvalidateAccount(Profile* profile);
void ReauthAccount(Profile* profile);

bool IsSidePanelEnabled();

BrowserWindowInterface* CreateBrowserWindow(Profile* profile);

// Helpers for the glic test client (chrome/test/data/webui/glic/test_client/),
// which adds an entry to its #invocationLog element for each
// notifyPanelWillOpen() and invoke() event. The log is newest-first.
// `guest_frame` is the main frame of the glic guest that runs the test client;
// it may be nullptr, in which case an error TestResult is returned.

// Returns the number of notifyPanelWillOpen() entries in the invocation log.
[[nodiscard]] TestResult<int> GetTestClientPanelWillOpenCount(
    content::RenderFrameHost* guest_frame);

// Returns the PanelOpeningData of the most recent notifyPanelWillOpen() entry
// in the invocation log, or an error if there is none.
[[nodiscard]] TestResult<base::DictValue> GetTestClientLatestPanelOpeningData(
    content::RenderFrameHost* guest_frame);

// Returns the number of invoke() entries in the invocation log.
[[nodiscard]] TestResult<int> GetTestClientInvokeCount(
    content::RenderFrameHost* guest_frame);

// Returns the InvokeOptions of the most recent invoke() entry in the
// invocation log, or an error if there is none.
[[nodiscard]] TestResult<base::DictValue> GetTestClientLatestInvokeOptions(
    content::RenderFrameHost* guest_frame);

// The active WebContents inside GlicView (guest or overlay).
DECLARE_ELEMENT_IDENTIFIER_VALUE(kGlicHostElementId);

// The glic guest contents (same WebContents as kGlicHostElementId when the
// guest is shown).
DECLARE_ELEMENT_IDENTIFIER_VALUE(kGlicContentsElementId);

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_TEST_SUPPORT_GLIC_TEST_UTIL_H_
