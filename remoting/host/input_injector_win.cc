// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/host/input_injector_win.h"

#include <windows.h>

#include <stdint.h>

#include <algorithm>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/memory/ptr_util.h"
#include "base/memory/ref_counted.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/single_thread_task_runner.h"
#include "remoting/base/util.h"
#include "remoting/host/clipboard.h"
#include "remoting/host/touch_injector_win.h"
#include "remoting/host/win/input_extra_info.h"
#include "remoting/proto/event.pb.h"
#include "ui/events/keycodes/dom/dom_code.h"
#include "ui/events/keycodes/dom/keycode_converter.h"

namespace remoting {

namespace {

using protocol::ClipboardEvent;
using protocol::KeyEvent;
using protocol::MouseEvent;
using protocol::TextEvent;
using protocol::TouchEvent;

UINT DefaultSendInput(base::span<INPUT> inputs) {
  return ::SendInput(static_cast<UINT>(inputs.size()), inputs.data(),
                     sizeof(INPUT));
}

SHORT DefaultGetKeyState(int virtual_key) {
  return ::GetKeyState(virtual_key);
}

// Parse move related operations from the input MouseEvent, and insert the
// result into output.
void ParseMouseMoveEvent(const MouseEvent& event, std::vector<INPUT>* output) {
  INPUT input = {0};
  input.type = INPUT_MOUSE;

  if (event.has_delta_x() && event.has_delta_y()) {
    input.mi.dx = event.delta_x();
    input.mi.dy = event.delta_y();
    input.mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_VIRTUALDESK;
  } else if (event.has_x() && event.has_y()) {
    int width = GetSystemMetrics(SM_CXVIRTUALSCREEN);
    int height = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    if (width > 1 && height > 1) {
      int x = std::clamp(event.x(), 0, width);
      int y = std::clamp(event.y(), 0, height);
      input.mi.dx = static_cast<int>((x * 65535) / (width - 1));
      input.mi.dy = static_cast<int>((y * 65535) / (height - 1));
      input.mi.dwFlags =
          MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK;
    }
  } else {
    return;
  }

  output->push_back(std::move(input));
}

// Parse click related operations from the input MouseEvent, and insert the
// result into output.
void ParseMouseClickEvent(const MouseEvent& event, std::vector<INPUT>* output) {
  if (event.has_button() && event.has_button_down()) {
    INPUT input = {0};
    input.type = INPUT_MOUSE;

    MouseEvent::MouseButton button = event.button();
    bool down = event.button_down();

    // If the host is configured to swap left & right buttons, inject swapped
    // events to un-do that re-mapping.
    if (GetSystemMetrics(SM_SWAPBUTTON)) {
      if (button == MouseEvent::BUTTON_LEFT) {
        button = MouseEvent::BUTTON_RIGHT;
      } else if (button == MouseEvent::BUTTON_RIGHT) {
        button = MouseEvent::BUTTON_LEFT;
      }
    }

    if (button == MouseEvent::BUTTON_MIDDLE) {
      input.mi.dwFlags = down ? MOUSEEVENTF_MIDDLEDOWN : MOUSEEVENTF_MIDDLEUP;
    } else if (button == MouseEvent::BUTTON_RIGHT) {
      input.mi.dwFlags = down ? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_RIGHTUP;
    } else if (button == MouseEvent::BUTTON_BACK) {
      input.mi.dwFlags = down ? MOUSEEVENTF_XDOWN : MOUSEEVENTF_XUP;
      input.mi.mouseData = XBUTTON1;
    } else if (button == MouseEvent::BUTTON_FORWARD) {
      input.mi.dwFlags = down ? MOUSEEVENTF_XDOWN : MOUSEEVENTF_XUP;
      input.mi.mouseData = XBUTTON2;
    } else {
      input.mi.dwFlags = down ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP;
    }

    output->push_back(std::move(input));
  }
}

// Parse wheel related operations from the input MouseEvent, and insert the
// result into output.
void ParseMouseWheelEvent(const MouseEvent& event, std::vector<INPUT>* output) {
  if (event.has_wheel_delta_x()) {
    int delta = static_cast<int>(event.wheel_delta_x());
    if (delta != 0) {
      INPUT input = {0};
      input.type = INPUT_MOUSE;
      input.mi.mouseData = delta;
      // According to MSDN, MOUSEEVENTF_HWHELL and MOUSEEVENTF_WHEEL are both
      // required for a horizontal wheel event.
      input.mi.dwFlags = MOUSEEVENTF_HWHEEL | MOUSEEVENTF_WHEEL;
      output->push_back(std::move(input));
    }
  }

  if (event.has_wheel_delta_y()) {
    int delta = static_cast<int>(event.wheel_delta_y());
    if (delta != 0) {
      INPUT input = {0};
      input.type = INPUT_MOUSE;
      input.mi.mouseData = delta;
      input.mi.dwFlags = MOUSEEVENTF_WHEEL;
      output->push_back(std::move(input));
    }
  }
}

// Check if the given USB keycode is CapsLock or NumLock.
bool IsLockKey(uint32_t usb_keycode) {
  return usb_keycode == static_cast<uint32_t>(ui::DomCode::CAPS_LOCK) ||
         usb_keycode == static_cast<uint32_t>(ui::DomCode::NUM_LOCK);
}

}  // namespace

// The actual implementation resides in InputInjectorWin::Core class.
class InputInjectorWin::Core : public base::RefCountedThreadSafe<Core> {
 public:
  Core(scoped_refptr<base::SingleThreadTaskRunner> main_task_runner,
       scoped_refptr<base::SingleThreadTaskRunner> ui_task_runner);

  Core(const Core&) = delete;
  Core& operator=(const Core&) = delete;

  // Mirrors the ClipboardStub interface.
  void InjectClipboardEvent(const ClipboardEvent& event);

  // Mirrors the InputStub interface.
  void InjectKeyEvent(const KeyEvent& event);
  void InjectTextEvent(const TextEvent& event);
  void InjectMouseEvent(const MouseEvent& event);
  void InjectTouchEvent(const TouchEvent& event);

  // Mirrors the InputInjector interface.
  void Start(std::unique_ptr<protocol::ClipboardStub> client_clipboard);

  void Stop();

  void SetSendInputCallbackForTesting(SendInputCallback callback);
  void SetGetKeyStateCallbackForTesting(GetKeyStateCallback callback);

 private:
  friend class base::RefCountedThreadSafe<Core>;
  virtual ~Core();

  void SendKeyboardInput(uint32_t flags,
                         uint16_t scancode,
                         uint16_t virtual_key);
  void SetLockStates(std::optional<bool> caps_lock,
                     std::optional<bool> num_lock);

  void HandleKey(const KeyEvent& event);
  void HandleText(const TextEvent& event);
  void HandleMouse(const MouseEvent& event);
  void HandleTouch(const TouchEvent& event);

  void StartTouchInjector();
  void StopTouchInjector();

  scoped_refptr<base::SingleThreadTaskRunner> main_task_runner_;
  scoped_refptr<base::SingleThreadTaskRunner> ui_task_runner_;
  std::unique_ptr<Clipboard> clipboard_;
  std::unique_ptr<TouchInjectorWin, base::OnTaskRunnerDeleter> touch_injector_;
  SendInputCallback send_input_callback_;
  GetKeyStateCallback get_key_state_callback_;
};

InputInjectorWin::InputInjectorWin(
    scoped_refptr<base::SingleThreadTaskRunner> main_task_runner,
    scoped_refptr<base::SingleThreadTaskRunner> ui_task_runner) {
  core_ = new Core(main_task_runner, ui_task_runner);
}

InputInjectorWin::~InputInjectorWin() {
  core_->Stop();
}

void InputInjectorWin::InjectClipboardEvent(const ClipboardEvent& event) {
  core_->InjectClipboardEvent(event);
}

void InputInjectorWin::InjectKeyEvent(const KeyEvent& event) {
  core_->InjectKeyEvent(event);
}

void InputInjectorWin::InjectTextEvent(const TextEvent& event) {
  core_->InjectTextEvent(event);
}

void InputInjectorWin::InjectMouseEvent(const MouseEvent& event) {
  core_->InjectMouseEvent(event);
}

void InputInjectorWin::InjectTouchEvent(const TouchEvent& event) {
  core_->InjectTouchEvent(event);
}

void InputInjectorWin::Start(
    std::unique_ptr<protocol::ClipboardStub> client_clipboard) {
  core_->Start(std::move(client_clipboard));
}

void InputInjectorWin::SetSendInputCallbackForTesting(
    SendInputCallback callback) {
  core_->SetSendInputCallbackForTesting(std::move(callback));  // IN-TEST
}

void InputInjectorWin::SetGetKeyStateCallbackForTesting(
    GetKeyStateCallback callback) {
  core_->SetGetKeyStateCallbackForTesting(std::move(callback));  // IN-TEST
}

InputInjectorWin::Core::Core(
    scoped_refptr<base::SingleThreadTaskRunner> main_task_runner,
    scoped_refptr<base::SingleThreadTaskRunner> ui_task_runner)
    : main_task_runner_(main_task_runner),
      ui_task_runner_(ui_task_runner),
      clipboard_(Clipboard::Create()),
      touch_injector_(nullptr, base::OnTaskRunnerDeleter(main_task_runner)),
      send_input_callback_(base::BindRepeating(&DefaultSendInput)),
      get_key_state_callback_(base::BindRepeating(&DefaultGetKeyState)) {}

void InputInjectorWin::Core::InjectClipboardEvent(const ClipboardEvent& event) {
  if (!ui_task_runner_->BelongsToCurrentThread()) {
    ui_task_runner_->PostTask(
        FROM_HERE, base::BindOnce(&Core::InjectClipboardEvent, this, event));
    return;
  }

  // |clipboard_| will ignore unknown MIME-types, and verify the data's format.
  clipboard_->InjectClipboardEvent(event);
}

void InputInjectorWin::Core::InjectKeyEvent(const KeyEvent& event) {
  if (!main_task_runner_->BelongsToCurrentThread()) {
    main_task_runner_->PostTask(
        FROM_HERE, base::BindOnce(&Core::InjectKeyEvent, this, event));
    return;
  }

  HandleKey(event);
}

void InputInjectorWin::Core::InjectTextEvent(const TextEvent& event) {
  if (!main_task_runner_->BelongsToCurrentThread()) {
    main_task_runner_->PostTask(
        FROM_HERE, base::BindOnce(&Core::InjectTextEvent, this, event));
    return;
  }

  HandleText(event);
}

void InputInjectorWin::Core::InjectMouseEvent(const MouseEvent& event) {
  if (!main_task_runner_->BelongsToCurrentThread()) {
    main_task_runner_->PostTask(
        FROM_HERE, base::BindOnce(&Core::InjectMouseEvent, this, event));
    return;
  }

  HandleMouse(event);
}

void InputInjectorWin::Core::InjectTouchEvent(const TouchEvent& event) {
  if (!main_task_runner_->BelongsToCurrentThread()) {
    main_task_runner_->PostTask(
        FROM_HERE, base::BindOnce(&Core::InjectTouchEvent, this, event));
    return;
  }

  HandleTouch(event);
}

void InputInjectorWin::Core::Start(
    std::unique_ptr<protocol::ClipboardStub> client_clipboard) {
  if (!ui_task_runner_->BelongsToCurrentThread()) {
    ui_task_runner_->PostTask(
        FROM_HERE,
        base::BindOnce(&Core::Start, this, std::move(client_clipboard)));
    return;
  }

  clipboard_->Start(std::move(client_clipboard));
  main_task_runner_->PostTask(FROM_HERE,
                              base::BindOnce(&Core::StartTouchInjector, this));
}

void InputInjectorWin::Core::Stop() {
  if (!ui_task_runner_->BelongsToCurrentThread()) {
    ui_task_runner_->PostTask(FROM_HERE, base::BindOnce(&Core::Stop, this));
    return;
  }

  clipboard_.reset();
  main_task_runner_->PostTask(FROM_HERE,
                              base::BindOnce(&Core::StopTouchInjector, this));
}

void InputInjectorWin::Core::StartTouchInjector() {
  DCHECK(main_task_runner_->BelongsToCurrentThread());
  DCHECK(!touch_injector_);
  touch_injector_.reset(new TouchInjectorWin());
  touch_injector_->Init();
}

void InputInjectorWin::Core::StopTouchInjector() {
  DCHECK(main_task_runner_->BelongsToCurrentThread());
  if (touch_injector_) {
    touch_injector_->Deinitialize();
    touch_injector_.reset();
  }
}

void InputInjectorWin::Core::SetSendInputCallbackForTesting(
    SendInputCallback callback) {
  DCHECK(main_task_runner_->BelongsToCurrentThread());
  DCHECK(callback);
  send_input_callback_ = std::move(callback);
}

void InputInjectorWin::Core::SetGetKeyStateCallbackForTesting(
    GetKeyStateCallback callback) {
  DCHECK(main_task_runner_->BelongsToCurrentThread());
  DCHECK(callback);
  get_key_state_callback_ = std::move(callback);
}

InputInjectorWin::Core::~Core() {}

void InputInjectorWin::Core::SendKeyboardInput(uint32_t flags,
                                               uint16_t scancode,
                                               uint16_t virtual_key) {
  // Populate a Windows INPUT structure for the event.
  INPUT input = {};
  input.type = INPUT_KEYBOARD;
  input.ki.time = 0;
  input.ki.dwFlags = flags;
  input.ki.wScan = scancode;
  input.ki.wVk = virtual_key;
  input.ki.dwExtraInfo = kCrdInputExtraInfo;

  if ((flags & KEYEVENTF_UNICODE) == 0) {
    // Windows scancodes are only 8-bit, so store the low-order byte into the
    // event and set the extended flag if any high-order bits are set. The only
    // high-order values we should see are 0xE0 or 0xE1. The extended bit
    // usually distinguishes keys with the same meaning, e.g. left & right
    // shift.
    input.ki.wScan &= 0xFF;
    if ((scancode & 0xFF00) != 0x0000) {
      input.ki.dwFlags |= KEYEVENTF_EXTENDEDKEY;
    }
  }

  if (send_input_callback_.Run(base::span_from_ref(input)) == 0) {
    PLOG(ERROR) << "Failed to inject a key event";
  }
}

void InputInjectorWin::Core::SetLockStates(std::optional<bool> caps_lock,
                                           std::optional<bool> num_lock) {
  if (caps_lock) {
    bool client_capslock_state = *caps_lock;
    bool host_capslock_state =
        (get_key_state_callback_.Run(VK_CAPITAL) & 1) != 0;
    if (client_capslock_state != host_capslock_state) {
      SendKeyboardInput(0, 0, VK_CAPITAL);
      SendKeyboardInput(KEYEVENTF_KEYUP, 0, VK_CAPITAL);
    }
  }

  if (num_lock) {
    bool client_numlock_state = *num_lock;
    bool host_numlock_state =
        (get_key_state_callback_.Run(VK_NUMLOCK) & 1) != 0;
    if (client_numlock_state != host_numlock_state) {
      SendKeyboardInput(0, 0, VK_NUMLOCK);
      SendKeyboardInput(KEYEVENTF_KEYUP, 0, VK_NUMLOCK);
    }
  }
}

void InputInjectorWin::Core::HandleKey(const KeyEvent& event) {
  // HostEventDispatcher should filter events missing the pressed field.
  DCHECK(event.has_pressed() && event.has_usb_keycode());

  // Reset the system idle suspend timeout.
  SetThreadExecutionState(ES_SYSTEM_REQUIRED);

  int scancode =
      ui::KeycodeConverter::UsbKeycodeToNativeKeycode(event.usb_keycode());

  // Ignore events which can't be mapped.
  if (scancode == ui::KeycodeConverter::InvalidNativeKeycode()) {
    return;
  }

  if (event.pressed() && !IsLockKey(event.usb_keycode())) {
    std::optional<bool> caps_lock;
    std::optional<bool> num_lock;

    // For caps lock, check both the new caps_lock field and the old lock_states
    // field.
    if (event.has_caps_lock_state()) {
      caps_lock = event.caps_lock_state();
    } else if (event.has_lock_states()) {
      caps_lock =
          (event.lock_states() & protocol::KeyEvent::LOCK_STATES_CAPSLOCK) != 0;
    }

    // Not all clients have a concept of num lock. Since there's no way to
    // distinguish these clients using the legacy lock_states field, only update
    // if the new num_lock field is specified.
    if (event.has_num_lock_state()) {
      num_lock = event.num_lock_state();
    }

    SetLockStates(caps_lock, num_lock);
  }

  uint32_t flags = event.pressed() ? 0 : KEYEVENTF_KEYUP;
  uint16_t virtual_key = 0;
  if (event.usb_keycode() == static_cast<uint32_t>(ui::DomCode::NUM_LOCK)) {
    // Windows does not interpret scancode 0xE045 (KEYEVENTF_SCANCODE |
    // KEYEVENTF_EXTENDEDKEY with wScan = 0x45) as VK_NUMLOCK, so injecting it
    // by scancode alone does not toggle the NumLock state. Inject it by virtual
    // key instead (SendKeyboardInput still populates wScan = 0x45 and
    // KEYEVENTF_EXTENDEDKEY from |scancode|).
    virtual_key = VK_NUMLOCK;
  } else {
    flags |= KEYEVENTF_SCANCODE;
  }
  VLOG(3) << "Injecting key " << (event.pressed() ? "down" : "up") << " event.";
  SendKeyboardInput(flags, scancode, virtual_key);
}

void InputInjectorWin::Core::HandleText(const TextEvent& event) {
  // HostEventDispatcher should filter events missing the pressed field.
  DCHECK(event.has_text());

  std::u16string text = base::UTF8ToUTF16(event.text());
  for (std::u16string::const_iterator it = text.begin(); it != text.end();
       ++it) {
    if (*it == '\n') {
      // The WM_CHAR event generated for carriage return is '\r', not '\n', and
      // some applications may check for VK_RETURN explicitly, so handle
      // newlines specially.
      SendKeyboardInput(0, 0, VK_RETURN);
      SendKeyboardInput(KEYEVENTF_KEYUP, 0, VK_RETURN);
    }
    SendKeyboardInput(KEYEVENTF_UNICODE, *it, 0);
    SendKeyboardInput(KEYEVENTF_UNICODE | KEYEVENTF_KEYUP, *it, 0);
  }
}

void InputInjectorWin::Core::HandleMouse(const MouseEvent& event) {
  // Reset the system idle suspend timeout.
  SetThreadExecutionState(ES_SYSTEM_REQUIRED);

  std::vector<INPUT> inputs;
  ParseMouseMoveEvent(event, &inputs);
  ParseMouseClickEvent(event, &inputs);
  ParseMouseWheelEvent(event, &inputs);

  for (auto& input : inputs) {
    input.mi.dwExtraInfo = kCrdInputExtraInfo;
  }

  if (!inputs.empty()) {
    if (send_input_callback_.Run(inputs) != inputs.size()) {
      PLOG(ERROR) << "Failed to inject a mouse event";
    }
  }
}

void InputInjectorWin::Core::HandleTouch(const TouchEvent& event) {
  if (touch_injector_) {
    touch_injector_->InjectTouchEvent(event);
  }
}

// static
std::unique_ptr<InputInjector> InputInjector::Create(
    scoped_refptr<base::SingleThreadTaskRunner> main_task_runner,
    scoped_refptr<base::SingleThreadTaskRunner> ui_task_runner) {
  return base::WrapUnique(
      new InputInjectorWin(main_task_runner, ui_task_runner));
}

// static
bool InputInjector::SupportsTouchEvents() {
  return true;
}

}  // namespace remoting
