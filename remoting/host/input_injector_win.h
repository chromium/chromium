// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef REMOTING_HOST_INPUT_INJECTOR_WIN_H_
#define REMOTING_HOST_INPUT_INJECTOR_WIN_H_

#include <windows.h>

#include <memory>

#include "base/containers/span.h"
#include "base/functional/callback.h"
#include "base/memory/scoped_refptr.h"
#include "remoting/host/input_injector.h"

namespace base {
class SingleThreadTaskRunner;
}  // namespace base

namespace remoting {

// A class to generate events on Windows.
class InputInjectorWin : public InputInjector {
 public:
  using SendInputCallback = base::RepeatingCallback<UINT(base::span<INPUT>)>;
  using GetKeyStateCallback = base::RepeatingCallback<SHORT(int)>;

  InputInjectorWin(scoped_refptr<base::SingleThreadTaskRunner> main_task_runner,
                   scoped_refptr<base::SingleThreadTaskRunner> ui_task_runner);

  InputInjectorWin(const InputInjectorWin&) = delete;
  InputInjectorWin& operator=(const InputInjectorWin&) = delete;

  ~InputInjectorWin() override;

  // ClipboardStub interface.
  void InjectClipboardEvent(const protocol::ClipboardEvent& event) override;

  // InputStub interface.
  void InjectKeyEvent(const protocol::KeyEvent& event) override;
  void InjectTextEvent(const protocol::TextEvent& event) override;
  void InjectMouseEvent(const protocol::MouseEvent& event) override;
  void InjectTouchEvent(const protocol::TouchEvent& event) override;

  // InputInjector interface.
  void Start(
      std::unique_ptr<protocol::ClipboardStub> client_clipboard) override;

  void SetSendInputCallbackForTesting(SendInputCallback callback);
  void SetGetKeyStateCallbackForTesting(GetKeyStateCallback callback);

 private:
  class Core;

  scoped_refptr<Core> core_;
};

}  // namespace remoting

#endif  // REMOTING_HOST_INPUT_INJECTOR_WIN_H_
