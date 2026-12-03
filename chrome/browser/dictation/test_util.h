// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_DICTATION_TEST_UTIL_H_
#define CHROME_BROWSER_DICTATION_TEST_UTIL_H_

#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>

#include "base/auto_reset.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "chrome/browser/dictation/dictation_context.h"
#include "chrome/browser/dictation/dictation_keyed_service.h"
#include "chrome/browser/dictation/dictation_multiplexer.h"
#include "chrome/browser/dictation/dom_target.h"
#include "chrome/browser/dictation/session_controller_delegate.h"
#include "chrome/browser/dictation/session_ui.h"
#include "chrome/browser/dictation/stream_provider.h"
#include "chrome/browser/dictation/target.h"
#include "chrome/common/extensions/api/dictation_private.h"
#include "content/public/browser/global_dom_node_id.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "services/device/public/cpp/test/test_wake_lock_provider.h"
#include "services/device/public/mojom/wake_lock_provider.mojom-forward.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/accelerators/global_accelerator_listener/global_accelerator_listener.h"

class Profile;

namespace content {
class RenderFrameHost;
class RenderWidgetHost;
class WebContents;
}  // namespace content

namespace extensions {
class Extension;
}

namespace dictation {

inline constexpr std::string_view kDictationTestExtensionId =
    "dfihfgggpgemecjdjahibncmmjlfjggp";

// A target that doesn't point to anything. Used only in unit tests where the
// target isn't actually used.
// TODO(b/531049588): Do not use in new tests.
TargetDetails EmptyTarget();
inline TargetDetails EmptyTargetId() {
  return EmptyTarget();
}

// Returns a target that points to the default element in the page. Currently
// this will be the focused element in the primary main frame.
// TODO(b/531049588): Do not use in new tests.
TargetDetails DefaultInPageTarget(content::WebContents* web_contents);
inline TargetDetails DefaultInPageTargetId(content::WebContents* web_contents) {
  return DefaultInPageTarget(web_contents);
}

// Returns a ScopedFeatureList that enables Dictation with common params for
// testing.
base::test::ScopedFeatureList CreateEnablingFeatureList();

// Loads an extension that provides an implementation of the connector
// extension in a "manual" mode usable from tests which prevents the extension
// from starting the speech API or responding to any events. Tests using this
// will manually simulate API calls from the extension using the send methods
// below.
const extensions::Extension* LoadTestExtensionInManualMode(Profile* profile);

// Simulates the connector extension sending a transcript update and blocks
// until the browser process processes the API call.
void ExtensionSendTranscriptUpdate(
    Profile* profile,
    DictationMultiplexer::StreamId stream_id,
    extensions::api::dictation_private::TranscriptionType type,
    std::string_view data);

// Simulates the connector extension sending a stream state update and blocks
// until the browser process processes the API call.
void ExtensionSendStreamStateUpdate(
    Profile* profile,
    DictationMultiplexer::StreamId stream_id,
    extensions::api::dictation_private::StreamState state,
    std::optional<int> error_code = std::nullopt);

// Blocks until the extension has received the OnStartStream event for the given
// stream ID.
void ExtensionWaitForStreamStart(Profile* profile,
                                 DictationMultiplexer::StreamId stream_id);

// Blocks until the extension has received the OnEndStream event for the given
// stream ID.
void ExtensionWaitForStreamEnd(Profile* profile,
                               DictationMultiplexer::StreamId stream_id);

// Blocks until the extension has received the OnStartStream event for the given
// stream ID, and returns the DictationContext containing the page context
// passed to the extension, or nullopt if no context was passed.
std::optional<DictationContext> ExtensionGetStartStreamDetails(
    Profile* profile,
    DictationMultiplexer::StreamId stream_id);

// Blocks until the extension has received the OnContextUpdate event for the
// given stream ID, and returns the DictationContext containing the page context
// passed to the extension.
DictationContext ExtensionGetUpdatedContext(
    Profile* profile,
    DictationMultiplexer::StreamId stream_id);

// There's no great way to wait on the dictation target to have fully
// committed text (i.e. visible to the page) so this function will poll until
// the editable shows the expected text. Return the string for ergonomics so
// that a failure can show up as a failing EXPECT_EQ.
std::string GetEditableExpectedText(content::RenderFrameHost* render_frame_host,
                                    std::string_view selector,
                                    std::string_view expected);

// Forwards a synthetic Enter key press (RawKeyDown, Char, KeyUp) to
// `widget_host` with `skip_if_unhandled` set to false so that
// RenderWidgetHost::KeyPressEventCallback listeners are invoked (unlike
// content::SimulateKeyPress, which sets skip_if_unhandled = true).
void ForwardEnterKeyPress(content::RenderWidgetHost* widget_host,
                          int modifiers);

// Returns the multiplexer StreamId of the attached `ListenerStreamProvider` on
// `controller`. CHECK-fails if there is no attached stream provider.
DictationMultiplexer::StreamId GetAttachedStreamIdForTesting(
    const SessionController& controller);

class MockStreamProvider : public StreamProvider {
 public:
  MockStreamProvider();
  ~MockStreamProvider() override;

  MOCK_METHOD(void, BindToTargetAndConnect, (Target & target), (override));
  MOCK_METHOD(void, DetachTarget, (), (override));
  MOCK_METHOD(void, Stop, (DictationStreamEndTrigger trigger), (override));
  MOCK_METHOD(void,
              OnTranscriptionUpdated,
              (const std::string& data, bool is_final),
              (override));
  MOCK_METHOD(void,
              OnStreamStateChanged,
              (StreamState state, StreamErrorReason reason),
              (override));
  MOCK_METHOD(StreamState, GetState, (), (const, override));
  MOCK_METHOD(Target*, GetTarget, (), (override));
  MOCK_METHOD(const Target*, GetTarget, (), (const, override));
};

class MockSessionUi : public SessionUi {
 public:
  MockSessionUi();
  ~MockSessionUi() override;

  bool show_reviewing_page_status() const {
    return show_reviewing_page_status_;
  }
  void set_show_reviewing_page_status(bool show) {
    show_reviewing_page_status_ = show;
  }

  void set_should_show_tab_indicator(bool show) {
    should_show_tab_indicator_ = show;
  }
  void set_should_register_global_hotkey(bool register_hotkey) {
    should_register_global_hotkey_ = register_hotkey;
  }

  bool ShouldShowTabIndicator() const override;
  bool ShouldRegisterGlobalHotkey() const override;
  base::TimeDelta GetAutoSessionEndDelay() const override;

  MOCK_METHOD(void,
              OnError,
              (StreamType stream_type, StreamErrorReason reason),
              (override));
  MOCK_METHOD(void, OnStopped, (), (override));
  MOCK_METHOD(void, UpdateAudioLevel, (float audio_level), (override));
  MOCK_METHOD(void,
              OnStartedStream,
              (content::GlobalDOMNodeId target_id),
              (override));

 private:
  bool show_reviewing_page_status_ = false;
  bool should_show_tab_indicator_ = true;
  bool should_register_global_hotkey_ = true;
};

class MockSessionControllerDelegate : public SessionControllerDelegate {
 public:
  MockSessionControllerDelegate();
  ~MockSessionControllerDelegate() override;

  MOCK_METHOD(content::BrowserContext*,
              GetBrowserContext,
              (),
              (const, override));
  MOCK_METHOD(std::unique_ptr<StreamProvider>,
              CreateStreamProvider,
              (SessionController & controller),
              (const, override));
  MOCK_METHOD(std::unique_ptr<SessionUi>,
              CreateUi,
              (SessionController & controller),
              (const, override));
  MOCK_METHOD(void,
              BindWakeLockProvider,
              (mojo::PendingReceiver<device::mojom::WakeLockProvider> receiver),
              (override));
  MOCK_METHOD(void, EndSession, (), (override));

  device::TestWakeLockProvider& wake_lock_provider() {
    return wake_lock_provider_;
  }

 private:
  device::TestWakeLockProvider wake_lock_provider_;
};

// A ui::GlobalAcceleratorListener that doesn't touch the OS. Use with
// ScopedFakeGlobalAcceleratorListener or pass directly to ScopedGlobalHotkey.
class FakeGlobalAcceleratorListener : public ui::GlobalAcceleratorListener {
 public:
  FakeGlobalAcceleratorListener();
  ~FakeGlobalAcceleratorListener() override;

  // Simulates the OS reporting that `accelerator` was struck. The accelerator
  // must be registered.
  void Press(const ui::Accelerator& accelerator);

  // When true, platform registration fails (as if another app owns the
  // accelerator).
  void set_fail_registration(bool fail) { fail_registration_ = fail; }
  void set_handled_externally(bool handled) { handled_externally_ = handled; }

  bool IsListeningFor(const ui::Accelerator& accelerator) const;

  // ui::GlobalAcceleratorListener:
  bool IsRegistrationHandledExternally() const override;

 private:
  // ui::GlobalAcceleratorListener:
  void StartListening() override;
  void StopListening() override;
  bool StartListeningForAccelerator(
      const ui::Accelerator& accelerator) override;
  void StopListeningForAccelerator(const ui::Accelerator& accelerator) override;

  bool fail_registration_ = false;
  bool handled_externally_ = false;
  std::set<ui::Accelerator> listening_;
};

// Installs a FakeGlobalAcceleratorListener for all HotkeyManagers for the
// lifetime of this object, so that tests never register real OS-wide hotkeys.
// Must be destroyed before `service` (e.g. in TearDownOnMainThread()). Ends any
// active session on destruction so nothing remains registered with the fake.
class ScopedFakeGlobalAcceleratorListener {
 public:
  explicit ScopedFakeGlobalAcceleratorListener(DictationKeyedService& service);
  ScopedFakeGlobalAcceleratorListener(
      const ScopedFakeGlobalAcceleratorListener&) = delete;
  ScopedFakeGlobalAcceleratorListener& operator=(
      const ScopedFakeGlobalAcceleratorListener&) = delete;
  ~ScopedFakeGlobalAcceleratorListener();

  FakeGlobalAcceleratorListener& listener() { return listener_; }

 private:
  const raw_ref<DictationKeyedService> service_;
  FakeGlobalAcceleratorListener listener_;
  base::AutoReset<ui::GlobalAcceleratorListener*> listener_override_;
};

// Uses a FakeGlobalAcceleratorListener so that tests never register real
// OS-wide hotkeys.
class MockDictationKeyedService : public DictationKeyedService {
 public:
  explicit MockDictationKeyedService(Profile* profile);
  ~MockDictationKeyedService() override;

  // DictationKeyedService:
  std::unique_ptr<StreamProvider> CreateStreamProvider(
      SessionController& controller) const override;
  std::unique_ptr<SessionUi> CreateUi(
      SessionController& controller) const override;
  void BindWakeLockProvider(
      mojo::PendingReceiver<device::mojom::WakeLockProvider> receiver) override;

  MOCK_METHOD(void, ToggleHotkeyHandler, (), (override));
  MOCK_METHOD(bool, PressAndHoldHotkeyHandler, (), (override));

  void set_ui_policy(bool show_tab_indicator, bool register_global_hotkey) {
    ui_show_tab_indicator_ = show_tab_indicator;
    ui_register_global_hotkey_ = register_global_hotkey;
  }

  void set_use_real_stream_provider(bool use_real) {
    use_real_stream_provider_ = use_real;
  }

  FakeGlobalAcceleratorListener& fake_global_listener() {
    return fake_global_listener_.listener();
  }
  device::TestWakeLockProvider& wake_lock_provider() {
    return wake_lock_provider_;
  }

 private:
  bool ui_show_tab_indicator_ = true;
  bool ui_register_global_hotkey_ = true;
  bool use_real_stream_provider_ = false;
  ScopedFakeGlobalAcceleratorListener fake_global_listener_{*this};
  device::TestWakeLockProvider wake_lock_provider_;
};

}  // namespace dictation

#endif  // CHROME_BROWSER_DICTATION_TEST_UTIL_H_
