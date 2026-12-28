// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <windows.h>

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/auto_reset.h"
#include "base/memory/weak_ptr.h"
#include "base/test/task_environment.h"
#include "remoting/base/errors.h"
#include "remoting/host/client_session_control.h"
#include "remoting/host/host_mock_objects.h"
#include "remoting/host/host_window.h"
#include "remoting/host/win/core_resource.h"
#include "remoting/host/win/host_window_win_util.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace remoting {

namespace {

using ::testing::_;
using ::testing::ReturnRef;

class FakeClientSessionControl : public MockClientSessionControl {
 public:
  explicit FakeClientSessionControl(std::string client_jid)
      : client_jid_(std::move(client_jid)) {
    EXPECT_CALL(*this, client_jid()).WillRepeatedly(ReturnRef(client_jid_));
  }

  FakeClientSessionControl(const FakeClientSessionControl&) = delete;
  FakeClientSessionControl& operator=(const FakeClientSessionControl&) = delete;
  ~FakeClientSessionControl() override = default;

  base::WeakPtr<ClientSessionControl> GetWeakPtr() {
    return weak_factory_.GetWeakPtr();
  }

 private:
  std::string client_jid_;
  base::WeakPtrFactory<FakeClientSessionControl> weak_factory_{this};
};

HWND FindDisconnectDialogOnCurrentThread() {
  HWND dialog_hwnd = nullptr;
  EnumThreadWindows(
      GetCurrentThreadId(),
      [](HWND hwnd, LPARAM lparam) -> BOOL {
        if (GetDlgItem(hwnd, IDC_DISCONNECT) != nullptr) {
          *reinterpret_cast<HWND*>(lparam) = hwnd;
          return FALSE;
        }
        return TRUE;
      },
      reinterpret_cast<LPARAM>(&dialog_hwnd));
  return dialog_hwnd;
}

TEST(DisconnectWindowWinTest,
     ExternalDestroyUnregistersHotKeyAndDisconnectsSession) {
  base::test::SingleThreadTaskEnvironment task_environment(
      base::test::TaskEnvironment::MainThreadType::UI);
  base::AutoReset<std::optional<bool>> hotkey_override =
      ScopedOverrideHotKeyRegistrationForTesting(true);
  int unregister_count = 0;
  base::AutoReset<int*> count_unregisters =
      ScopedCountHotKeyUnregistrationsForTesting(&unregister_count);

  testing::NiceMock<FakeClientSessionControl> client_session_control(
      "user@domain/rest-of-jid");
  std::unique_ptr<HostWindow> window = HostWindow::CreateDisconnectWindow();
  ASSERT_NE(window, nullptr);
  window->Start(client_session_control.GetWeakPtr());

  HWND dialog_hwnd = FindDisconnectDialogOnCurrentThread();
  ASSERT_NE(dialog_hwnd, nullptr);
  EXPECT_EQ(unregister_count, 0);

  EXPECT_CALL(client_session_control, DisconnectSession(ErrorCode::OK, _, _))
      .Times(1);
  DestroyWindow(dialog_hwnd);
  testing::Mock::VerifyAndClearExpectations(&client_session_control);

  EXPECT_EQ(unregister_count, 1);
  EXPECT_FALSE(IsWindow(dialog_hwnd));
  window.reset();
  EXPECT_EQ(unregister_count, 1);
}

}  // namespace

}  // namespace remoting
