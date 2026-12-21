// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <string>
#include <string_view>
#include <utility>

#include "base/location.h"
#include "base/memory/raw_ref.h"
#include "base/run_loop.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/dictation/dictation_interactive_browser_test_base.h"
#include "chrome/browser/dictation/dictation_keyed_service.h"
#include "chrome/browser/dictation/dom_target.h"
#include "chrome/browser/dictation/features.h"
#include "chrome/browser/dictation/hotkey_manager.h"
#include "chrome/browser/dictation/listener_stream_provider.h"
#include "chrome/browser/dictation/target.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/voice/features.h"
#include "chrome/browser/voice/hotkeys/hotkey_hold_watcher.h"
#include "chrome/browser/voice/hotkeys/modifier_key_press_observer.h"
#include "chrome/common/pref_names.h"
#include "components/prefs/pref_service.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/accelerators/command.h"
#include "ui/base/page_transition_types.h"
#include "ui/events/event.h"
#include "ui/events/event_constants.h"
#include "ui/events/keycodes/dom/dom_code.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/events/types/event_type.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_delegate.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_LINUX)
#include "ui/views/interaction/interaction_test_util_views.h"
#endif

namespace dictation {

class DictationHotkeysInteractiveUiTest
    : public DictationInteractiveBrowserTestBase {
 protected:
  // Centralizes simulated hotkey entry points for toggle and press-and-hold
  // tests.
  class HotkeySimulator {
   public:
    HotkeySimulator(DictationHotkeysInteractiveUiTest& test,
                    ui::Accelerator toggle,
                    ui::Accelerator hold)
        : test_(test), toggle_(toggle), hold_(hold) {}

    std::string toggle_string() const {
      return toggle_.IsEmpty() ? std::string()
                               : ui::Command::AcceleratorToString(toggle_);
    }

    std::string hold_string() const {
      return hold_.IsEmpty() ? std::string()
                             : ui::Command::AcceleratorToString(hold_);
    }

    MultiStep SendToggle() {
      return test_->Steps(
          test_->SendAccelerator(kBrowserViewElementId, toggle_),
          test_->Do([this] {
            // When toggle and press-and-hold share the same shortcut, on Aura
            // (Linux/Win/CrOS) `SendAccelerator` invokes
            // `FocusManager::ProcessAccelerator` without synthesizing a native
            // KeyUp event, so dispatch the release event if the hold watcher is
            // waiting for it.
            if (voice::HotkeyHoldWatcher* watcher = test_->hold_watcher()) {
              ui::KeyEvent release_event(ui::EventType::kKeyReleased,
                                         toggle_.key_code(),
                                         toggle_.modifiers());
              watcher->OnEvent(release_event);
            }
          }));
    }

    MultiStep StartHold() {
      return test_->Steps(test_->Do([this] {
        auto* service = DictationKeyedService::Get(test_->profile());
        ASSERT_NE(service->hotkey_manager_for_testing(), nullptr);
        EXPECT_TRUE(
            service->hotkey_manager_for_testing()->AcceleratorPressed(hold_));
      }));
    }

    MultiStep EndHold() {
      return test_->Steps(test_->Do([this] {
        voice::HotkeyHoldWatcher* watcher = test_->hold_watcher();
        ASSERT_NE(watcher, nullptr);
        ui::KeyEvent release_event(ui::EventType::kKeyReleased,
                                   hold_.key_code(), hold_.modifiers());
        watcher->OnEvent(release_event);
      }));
    }

   private:
    raw_ref<DictationHotkeysInteractiveUiTest> test_;
    ui::Accelerator toggle_;
    ui::Accelerator hold_;
  };

  voice::HotkeyHoldWatcher* hold_watcher() {
    HotkeyManager* manager = dictation_service().hotkey_manager_for_testing();
    return manager ? manager->hold_watcher_for_testing() : nullptr;
  }

  // Waits for `duration` while allowing timer tasks to run.
  StepBuilder Sleep(base::TimeDelta duration) {
    return Do([duration] {
      // Have to allow nestable tasks to use this within a `RunTestSequence()`
      // call.
      base::RunLoop run_loop(base::RunLoop::Type::kNestableTasksAllowed);
      base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
          FROM_HERE, run_loop.QuitClosure(), duration);
      run_loop.Run();
    });
  }

  void NavigateAndConfigureHotkeys(const GURL& url,
                                   std::string_view toggle_hotkey,
                                   std::string_view press_and_hold_hotkey) {
    // Hotkeys are only enabled once onboarding completes.
    profile()->GetPrefs()->SetBoolean(prefs::kPrefDictationOnboardingCompleted,
                                      true);
    profile()->GetPrefs()->SetString(prefs::kVoiceTypingHotkey, toggle_hotkey);
    profile()->GetPrefs()->SetString(prefs::kVoiceTypingPressAndHoldHotkey,
                                     press_and_hold_hotkey);
    DictationKeyedService::Get(profile())->DidInstallConnector();

    ASSERT_TRUE(content::NavigateToURL(web_contents(), url));
    content::SimulateEndOfPaintHoldingOnPrimaryMainFrame(web_contents());
    content::MainThreadFrameObserver frame_observer(
        web_contents()->GetPrimaryMainFrame()->GetRenderWidgetHost());
    frame_observer.Wait();
  }

 private:
  base::test::ScopedFeatureList press_and_hold_feature_{kDictationPressAndHold};
};

IN_PROC_BROWSER_TEST_F(DictationHotkeysInteractiveUiTest,
                       HotkeyStartEndSession) {
  HotkeySimulator hotkeys(
      *this,
      /*toggle=*/ui::Accelerator(ui::VKEY_D, ui::EF_ALT_DOWN),
      /*hold=*/ui::Accelerator());
  NavigateAndConfigureHotkeys(
      embedded_test_server()->GetURL("/textinput/simple_textarea.html"),
      hotkeys.toggle_string(), hotkeys.hold_string());

  // clang-format off
  RunTestSequence(
    ActivateSurface(kBrowserViewElementId),
    Do([this] {
      FocusTextarea();

      auto* focused_frame = web_contents()->GetFocusedFrame();
      ASSERT_NE(focused_frame, nullptr);
      EXPECT_EQ(focused_frame->GetFocusedEditableLevel(),
                content::EditableLevel::kPlaintextEditable);

      auto* service = DictationKeyedService::Get(profile());
      ASSERT_NE(service, nullptr);
      ASSERT_TRUE(service->IsEnabledAndReady());
      ASSERT_EQ(service->session_controller(), nullptr);

      // Verify the browser under test. GetLastActiveBrowser is preferred over
      // GetActiveBrowser here to avoid test flakiness due to async focus
      // propagation.
      auto* active_browser =
          GlobalBrowserCollection::GetInstance()->GetLastActiveBrowser();
      ASSERT_NE(active_browser, nullptr);
      EXPECT_EQ(active_browser, browser());
    }),

    hotkeys.SendToggle(),

    Do([this] {
      auto* service = DictationKeyedService::Get(profile());
      ASSERT_NE(service->session_controller(), nullptr);
      // ToggleHotkeyHandler does not attach a HotkeyHoldWatcher.
      EXPECT_EQ(hold_watcher(), nullptr);
      auto* stream_provider =
          service->session_controller()->attached_stream_provider();
      ASSERT_NE(stream_provider, nullptr);
      auto* target = stream_provider->GetTarget();
      ASSERT_NE(target, nullptr);
      ASSERT_NE(target->AsDomTarget(), nullptr);

      std::optional<int> expected_node_id = content::GetDOMNodeId(
          *web_contents()->GetPrimaryMainFrame(), "#text_id");
      ASSERT_TRUE(expected_node_id.has_value());
      EXPECT_EQ(
          target->AsDomTarget()->global_dom_node_id().target_element_dom_id,
          blink::DOMNodeIdType(*expected_node_id));
    }),

    hotkeys.SendToggle(),

    Do([this] {
      auto* service = DictationKeyedService::Get(profile());
      EXPECT_NE(service->session_controller(), nullptr);
      EXPECT_EQ(service->session_controller()->attached_stream_provider(),
                nullptr);
    })
  );
  // clang-format on
}

IN_PROC_BROWSER_TEST_F(DictationHotkeysInteractiveUiTest,
                       PressAndHoldHotkeyStartAndReleaseEndsStream) {
  HotkeySimulator hotkeys(
      *this,
      /*toggle=*/ui::Accelerator(ui::VKEY_D, ui::EF_ALT_DOWN),
      /*hold=*/
      ui::Accelerator(ui::VKEY_D, ui::EF_ALT_DOWN | ui::EF_SHIFT_DOWN));
  NavigateAndConfigureHotkeys(
      embedded_test_server()->GetURL("/textinput/simple_textarea.html"),
      hotkeys.toggle_string(), hotkeys.hold_string());

  // clang-format off
  RunTestSequence(
    ActivateSurface(kBrowserViewElementId),
    Do([this] {
      FocusTextarea();
    }),

    hotkeys.StartHold(),
    Do([this] {
      auto* service = DictationKeyedService::Get(profile());
      EXPECT_EQ(
          service->session_controller()
              ? service->session_controller()->attached_stream_provider()
              : nullptr,
          nullptr);
      ASSERT_NE(hold_watcher(), nullptr);
      EXPECT_EQ(
          hold_watcher()->hold_threshold_for_testing(),
          kDictationPressAndHoldThreshold.Get());
      EXPECT_FALSE(
          hold_watcher()->is_press_and_hold_mode());
    }),

    // Holding past `kDictationPressAndHoldThreshold` starts Dictation in
    // press-and-hold mode, and releasing the key ends the stream.
    Sleep(kDictationPressAndHoldThreshold.Get()),
    Do([this] {
      auto* service = DictationKeyedService::Get(profile());
      ASSERT_NE(service->session_controller(), nullptr);
      ASSERT_NE(service->session_controller()->attached_stream_provider(),
                nullptr);
      ASSERT_NE(hold_watcher(), nullptr);
      EXPECT_TRUE(hold_watcher()->is_press_and_hold_mode());
    }),
    hotkeys.EndHold(),

    Do([this] {
      auto* service = DictationKeyedService::Get(profile());
      EXPECT_EQ(hold_watcher(), nullptr);
      EXPECT_EQ(service->session_controller()->attached_stream_provider(),
                nullptr);
    })
  );
  // clang-format on
}

IN_PROC_BROWSER_TEST_F(DictationHotkeysInteractiveUiTest,
                       PressAndHoldHotkeyTapDoesNotStartDictation) {
  HotkeySimulator hotkeys(
      *this,
      /*toggle=*/ui::Accelerator(ui::VKEY_D, ui::EF_ALT_DOWN),
      /*hold=*/
      ui::Accelerator(ui::VKEY_D, ui::EF_ALT_DOWN | ui::EF_SHIFT_DOWN));
  NavigateAndConfigureHotkeys(
      embedded_test_server()->GetURL("/textinput/simple_textarea.html"),
      hotkeys.toggle_string(), hotkeys.hold_string());

  // clang-format off
  RunTestSequence(
    ActivateSurface(kBrowserViewElementId),
    Do([this] {
      FocusTextarea();
    }),

    // Releasing a dedicated press-and-hold hotkey before
    // `kDictationPressAndHoldThreshold` doesn't start Dictation, since it isn't
    // also the toggle hotkey.
    hotkeys.StartHold(),
    hotkeys.EndHold(),
    Do([this] {
      auto* service = DictationKeyedService::Get(profile());
      EXPECT_EQ(hold_watcher(), nullptr);
      EXPECT_EQ(
          service->session_controller()
              ? service->session_controller()->attached_stream_provider()
              : nullptr,
          nullptr);
    })
  );
  // clang-format on
}

IN_PROC_BROWSER_TEST_F(DictationHotkeysInteractiveUiTest,
                       SharedHotkeyQuickTapStaysInToggleMode) {
  // Configure both toggle and press-and-hold to the SAME shortcut.
  HotkeySimulator hotkeys(
      *this,
      /*toggle=*/ui::Accelerator(ui::VKEY_D, ui::EF_ALT_DOWN),
      /*hold=*/ui::Accelerator(ui::VKEY_D, ui::EF_ALT_DOWN));
  NavigateAndConfigureHotkeys(
      embedded_test_server()->GetURL("/textinput/simple_textarea.html"),
      hotkeys.toggle_string(), hotkeys.hold_string());

  // clang-format off
  RunTestSequence(
    ActivateSurface(kBrowserViewElementId),
    Do([this] {
      FocusTextarea();
    }),

    // Quick tap (< `kDictationSharedHotkeyPressAndHoldThreshold`):
    // `HotkeyHoldWatcher` observes KeyUp before the threshold and keeps the
    // stream active in toggle mode.
    hotkeys.SendToggle(),
    Do([this] {
      auto* service = DictationKeyedService::Get(profile());
      ASSERT_NE(service->session_controller(), nullptr);
      EXPECT_EQ(hold_watcher(), nullptr);
      EXPECT_NE(service->session_controller()->attached_stream_provider(),
                nullptr);
    }),

    // Second hotkey press toggles the stream off.
    hotkeys.SendToggle(),
    Do([this] {
      auto* service = DictationKeyedService::Get(profile());
      EXPECT_EQ(service->session_controller()->attached_stream_provider(),
                nullptr);
    })
  );
  // clang-format on
}

IN_PROC_BROWSER_TEST_F(DictationHotkeysInteractiveUiTest,
                       SharedHotkeyHoldPastThresholdEndsOnRelease) {
  // Configure both toggle and press-and-hold to the SAME shortcut.
  HotkeySimulator hotkeys(
      *this,
      /*toggle=*/ui::Accelerator(ui::VKEY_D, ui::EF_ALT_DOWN),
      /*hold=*/ui::Accelerator(ui::VKEY_D, ui::EF_ALT_DOWN));
  NavigateAndConfigureHotkeys(
      embedded_test_server()->GetURL("/textinput/simple_textarea.html"),
      hotkeys.toggle_string(), hotkeys.hold_string());

  // clang-format off
  RunTestSequence(
    ActivateSurface(kBrowserViewElementId),
    Do([this] {
      FocusTextarea();
    }),

    // Hold PAST `kDictationSharedHotkeyPressAndHoldThreshold`: starts Dictation
    // in press-and-hold mode and stops when the key or modifier is released.
    hotkeys.StartHold(),
    Do([this] {
      auto* service = DictationKeyedService::Get(profile());
      EXPECT_EQ(
          service->session_controller()
              ? service->session_controller()->attached_stream_provider()
              : nullptr,
          nullptr);
      ASSERT_NE(hold_watcher(), nullptr);
      EXPECT_EQ(
          hold_watcher()->hold_threshold_for_testing(),
          kDictationSharedHotkeyPressAndHoldThreshold.Get());
    }),

    Sleep(kDictationSharedHotkeyPressAndHoldThreshold.Get()),
    Do([this] {
      auto* service = DictationKeyedService::Get(profile());
      ASSERT_NE(service->session_controller(), nullptr);
      ASSERT_NE(service->session_controller()->attached_stream_provider(),
                nullptr);
      ASSERT_NE(hold_watcher(), nullptr);
      EXPECT_TRUE(hold_watcher()->is_press_and_hold_mode());
    }),
    hotkeys.EndHold(),

    Do([this] {
      auto* service = DictationKeyedService::Get(profile());
      EXPECT_EQ(hold_watcher(), nullptr);
      EXPECT_EQ(service->session_controller()->attached_stream_provider(),
                nullptr);
    })
  );
  // clang-format on
}

IN_PROC_BROWSER_TEST_F(DictationHotkeysInteractiveUiTest,
                       TabSwitchBeforeThresholdCancelsWatchWithoutStarting) {
  HotkeySimulator hotkeys(
      *this,
      /*toggle=*/ui::Accelerator(ui::VKEY_D, ui::EF_ALT_DOWN),
      /*hold=*/
      ui::Accelerator(ui::VKEY_D, ui::EF_ALT_DOWN | ui::EF_SHIFT_DOWN));
  NavigateAndConfigureHotkeys(
      embedded_test_server()->GetURL("/textinput/simple_textarea.html"),
      hotkeys.toggle_string(), hotkeys.hold_string());

  // clang-format off
  RunTestSequence(
    ActivateSurface(kBrowserViewElementId),
    Do([this] { FocusTextarea(); }),

    hotkeys.StartHold(),
    Do([this] {
      ASSERT_NE(hold_watcher(), nullptr);
      ASSERT_TRUE(
          AddTabAtIndex(1, GURL("about:blank"), ui::PAGE_TRANSITION_TYPED));
      EXPECT_EQ(hold_watcher(), nullptr);
    }),

    // Pending tasks must not start Dictation after the watch is cancelled.
    Do([this] {
      base::RunLoop run_loop(base::RunLoop::Type::kNestableTasksAllowed);
      base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE, run_loop.QuitClosure());
      run_loop.Run();
      auto* service = DictationKeyedService::Get(profile());
      EXPECT_EQ(hold_watcher(), nullptr);
      EXPECT_EQ(
          service->session_controller()
              ? service->session_controller()->attached_stream_provider()
              : nullptr,
          nullptr);
    })
  );
  // clang-format on
}

IN_PROC_BROWSER_TEST_F(DictationHotkeysInteractiveUiTest,
                       TabSwitchAfterThresholdAbortsHoldAndEndsStream) {
  HotkeySimulator hotkeys(
      *this,
      /*toggle=*/ui::Accelerator(ui::VKEY_D, ui::EF_ALT_DOWN),
      /*hold=*/
      ui::Accelerator(ui::VKEY_D, ui::EF_ALT_DOWN | ui::EF_SHIFT_DOWN));
  NavigateAndConfigureHotkeys(
      embedded_test_server()->GetURL("/textinput/simple_textarea.html"),
      hotkeys.toggle_string(), hotkeys.hold_string());

  // clang-format off
  RunTestSequence(
    ActivateSurface(kBrowserViewElementId),
    Do([this] { FocusTextarea(); }),

    hotkeys.StartHold(),
    Do([this] {
      ASSERT_NE(hold_watcher(), nullptr);
      hold_watcher()->TriggerHoldThresholdForTesting();

      auto* service = DictationKeyedService::Get(profile());
      ASSERT_NE(service->session_controller(), nullptr);
      ASSERT_NE(service->session_controller()->attached_stream_provider(),
                nullptr);
      ASSERT_NE(hold_watcher(), nullptr);
      EXPECT_TRUE(hold_watcher()->is_press_and_hold_mode());

      ASSERT_TRUE(
          AddTabAtIndex(1, GURL("about:blank"), ui::PAGE_TRANSITION_TYPED));
      EXPECT_EQ(hold_watcher(), nullptr);
      EXPECT_EQ(service->session_controller()->attached_stream_provider(),
                nullptr);
    })
  );
  // clang-format on
}

// Press-and-hold with a modifier by itself (Right Ctrl) as the hotkey. Holding
// a key can't be simulated end to end, so the key events are sent directly to
// the observer and the hold watcher.
class DictationSingleKeyHotkeysInteractiveUiTest
    : public DictationHotkeysInteractiveUiTest {
 protected:
  void SetUpOnMainThread() override {
    DictationHotkeysInteractiveUiTest::SetUpOnMainThread();
    NavigateAndConfigureHotkeys(
        embedded_test_server()->GetURL("/textinput/simple_textarea.html"),
        /*toggle_hotkey=*/"Alt+D", /*press_and_hold_hotkey=*/"ControlRight");
  }

  bool IsStreamAttached() {
    auto* controller = dictation_service().session_controller();
    return controller && controller->attached_stream_provider();
  }

  // Presses Right Ctrl, as the hotkey's observer sees it.
  StepBuilder PressRightCtrl() {
    return Do([this] {
      HotkeyManager* manager = dictation_service().hotkey_manager_for_testing();
      ASSERT_NE(manager, nullptr);
      ASSERT_NE(manager->modifier_key_observer_for_testing(), nullptr);
      manager->modifier_key_observer_for_testing()->OnEvent(
          ui::KeyEvent(ui::EventType::kKeyPressed, ui::VKEY_CONTROL,
                       ui::DomCode::CONTROL_RIGHT, ui::EF_CONTROL_DOWN));
    });
  }

  // Sends a key event to the hold watcher, as its event monitor does.
  StepBuilder SendKeyToHoldWatcher(ui::EventType type,
                                   ui::KeyboardCode key_code,
                                   ui::DomCode code,
                                   int flags) {
    return Do([this, type, key_code, code, flags] {
      ASSERT_NE(hold_watcher(), nullptr);
      hold_watcher()->OnEvent(ui::KeyEvent(type, key_code, code, flags));
    });
  }

  StepBuilder ReleaseRightCtrl() {
    return SendKeyToHoldWatcher(ui::EventType::kKeyReleased, ui::VKEY_CONTROL,
                                ui::DomCode::CONTROL_RIGHT, ui::EF_NONE);
  }

  StepBuilder CheckStreamAttached(bool attached) {
    return CheckResult([this] { return IsStreamAttached(); }, attached);
  }

  StepBuilder CheckHoldWatched(bool watched) {
    return CheckResult([this] { return hold_watcher() != nullptr; }, watched);
  }

 private:
  base::test::ScopedFeatureList single_key_feature_{
      voice::kVoiceSingleKeyHotkeys};
};

IN_PROC_BROWSER_TEST_F(DictationSingleKeyHotkeysInteractiveUiTest,
                       HoldStartsAtThresholdAndReleaseEndsStream) {
  // clang-format off
  RunTestSequence(
    ActivateSurface(kBrowserViewElementId),
    Do([this] { FocusTextarea(); }),

    // The press itself doesn't start Dictation: it may be the start of e.g.
    // Ctrl+C.
    PressRightCtrl(),
    CheckHoldWatched(true),
    CheckStreamAttached(false),
    Do([this] {
      EXPECT_EQ(hold_watcher()->hold_threshold_for_testing(),
                voice::kModifierKeyHoldThreshold.Get());
    }),

    Sleep(voice::kModifierKeyHoldThreshold.Get()),
    CheckStreamAttached(true),

    ReleaseRightCtrl(),
    CheckHoldWatched(false),
    CheckStreamAttached(false)
  );
  // clang-format on
}

// A modifier-only hotkey is push-to-talk only: a tap, e.g. of a shortcut the
// user changed their mind about, doesn't start Dictation.
IN_PROC_BROWSER_TEST_F(DictationSingleKeyHotkeysInteractiveUiTest,
                       TapDoesNotStartDictation) {
  // clang-format off
  RunTestSequence(
    ActivateSurface(kBrowserViewElementId),
    Do([this] { FocusTextarea(); }),

    PressRightCtrl(),
    ReleaseRightCtrl(),
    CheckHoldWatched(false),
    CheckStreamAttached(false)
  );
  // clang-format on
}

// While Dictation is already listening (started with the toggle hotkey), a
// press of the modifier-only hotkey does nothing.
IN_PROC_BROWSER_TEST_F(DictationSingleKeyHotkeysInteractiveUiTest,
                       PressWhileListeningDoesNothing) {
  // clang-format off
  RunTestSequence(
    ActivateSurface(kBrowserViewElementId),
    Do([this] { FocusTextarea(); }),

    SendAccelerator(kBrowserViewElementId,
                    ui::Accelerator(ui::VKEY_D, ui::EF_ALT_DOWN)),
    CheckStreamAttached(true),

    PressRightCtrl(),
    CheckHoldWatched(false),
    Sleep(voice::kModifierKeyHoldThreshold.Get()),
    CheckStreamAttached(true)
  );
  // clang-format on
}

// E.g. Ctrl+C: the press was meant for another shortcut, so Dictation doesn't
// start, neither now nor once the hold threshold would have been reached.
IN_PROC_BROWSER_TEST_F(DictationSingleKeyHotkeysInteractiveUiTest,
                       OtherKeyBeforeThresholdDoesNotStartDictation) {
  // clang-format off
  RunTestSequence(
    ActivateSurface(kBrowserViewElementId),
    Do([this] { FocusTextarea(); }),

    PressRightCtrl(),
    SendKeyToHoldWatcher(ui::EventType::kKeyPressed, ui::VKEY_C,
                         ui::DomCode::US_C, ui::EF_CONTROL_DOWN),
    CheckHoldWatched(false),
    Sleep(voice::kModifierKeyHoldThreshold.Get()),
    CheckStreamAttached(false)
  );
  // clang-format on
}

// ModifierKeyPressObserver observes all windows in the browser process. A press
// while a non-browser window (e.g. Task Manager or undocked DevTools) is active
// must not start Dictation in the inactive background browser window.
IN_PROC_BROWSER_TEST_F(DictationSingleKeyHotkeysInteractiveUiTest,
                       PressWhileNonBrowserWindowActiveDoesNothing) {
#if BUILDFLAG(IS_LINUX)
  if (views::test::InteractionTestUtilSimulatorViews::IsWayland()) {
    GTEST_SKIP()
        << "Programmatic window activation is not supported in the Weston "
           "reference implementation of Wayland used by test bots.";
  }
#endif

  views::WidgetDelegate non_browser_delegate;
  non_browser_delegate.SetCanActivate(true);
  views::Widget non_browser_widget;

  // clang-format off
  RunTestSequence(
    ActivateSurface(kBrowserViewElementId),
    Do([this, &non_browser_delegate, &non_browser_widget] {
      FocusTextarea();
      views::Widget::InitParams params(
          views::Widget::InitParams::CLIENT_OWNS_WIDGET,
          views::Widget::InitParams::TYPE_WINDOW);
      params.delegate = &non_browser_delegate;
      params.bounds = gfx::Rect(100, 100, 200, 200);
      params.context = BrowserView::GetBrowserViewForBrowser(browser())
                           ->GetWidget()
                           ->GetNativeWindow();
      non_browser_widget.Init(std::move(params));
      non_browser_widget.Show();
      non_browser_widget.Activate();
      ASSERT_TRUE(
          base::test::RunUntil([this] { return !browser()->IsActive(); }));
      ASSERT_EQ(GlobalBrowserCollection::GetInstance()->GetLastActiveBrowser(),
                browser());
    }),

    PressRightCtrl(),
    CheckHoldWatched(false),
    CheckHasSession(false)
  );
  // clang-format on
}

}  // namespace dictation
