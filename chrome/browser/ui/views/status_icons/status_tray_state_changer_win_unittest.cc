// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/status_icons/status_tray_state_changer_win.h"

#include <wrl/client.h>
#include <wrl/implements.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "testing/gtest/include/gtest/gtest.h"

class StatusTrayStateChangerWinUnitTest : public testing::Test {
 protected:
  static constexpr UINT kTestIconId = 7;

  static HWND TestHwnd() {
    return reinterpret_cast<HWND>(static_cast<uintptr_t>(0x1234));
  }

  class FakeTrayNotify
      : public Microsoft::WRL::RuntimeClass<
            Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
            StatusTrayStateChangerWin::ITrayNotifyWin8> {
   public:
    FakeTrayNotify() = default;

    void ConfigureNotify(std::wstring exe_name,
                         HWND hwnd,
                         UINT icon_id,
                         DWORD preference) {
      invoke_notify_ = true;
      notify_exe_name_ = std::move(exe_name);
      notify_hwnd_ = hwnd;
      notify_icon_id_ = icon_id;
      notify_preference_ = preference;
    }

    void set_register_hr(HRESULT hr) { register_hr_ = hr; }
    void set_unregister_hr(HRESULT hr) { unregister_hr_ = hr; }
    void set_set_preference_hr(HRESULT hr) { set_preference_hr_ = hr; }
    void set_callback_id_to_return(ULONG id) { callback_id_to_return_ = id; }

    int register_calls() const { return register_calls_; }
    int unregister_calls() const { return unregister_calls_; }
    std::optional<ULONG> unregistered_callback_id() const {
      return unregistered_callback_id_;
    }
    bool has_registered_callback() const {
      return registered_callback_ != nullptr;
    }
    int set_preference_calls() const { return set_preference_calls_; }
    std::optional<DWORD> last_preference() const { return last_preference_; }
    const std::optional<std::wstring>& last_exe_name() const {
      return last_exe_name_;
    }

    HRESULT InvokeRegisteredNotify(std::wstring exe_name,
                                   HWND hwnd,
                                   UINT icon_id,
                                   DWORD preference) {
      if (!registered_callback_) {
        return E_UNEXPECTED;
      }
      NOTIFYITEM item = {};
      item.exe_name = exe_name.data();
      item.hwnd = hwnd;
      item.id = icon_id;
      item.preference = preference;
      return registered_callback_->Notify(0, &item);
    }

    IFACEMETHODIMP RegisterCallback(INotificationCB* callback,
                                    ULONG* callback_id) override {
      ++register_calls_;
      if (callback_id) {
        *callback_id = callback_id_to_return_;
      }
      if (SUCCEEDED(register_hr_)) {
        registered_callback_ = callback;
      }
      if (invoke_notify_ && callback) {
        NOTIFYITEM item = {};
        item.exe_name = notify_exe_name_.data();
        item.hwnd = notify_hwnd_;
        item.id = notify_icon_id_;
        item.preference = notify_preference_;
        callback->Notify(0, &item);
      }
      return register_hr_;
    }

    IFACEMETHODIMP UnregisterCallback(ULONG callback_id) override {
      ++unregister_calls_;
      unregistered_callback_id_ = callback_id;
      if (SUCCEEDED(unregister_hr_)) {
        registered_callback_.Reset();
      }
      return unregister_hr_;
    }

    IFACEMETHODIMP SetPreference(const NOTIFYITEM* notify_item) override {
      ++set_preference_calls_;
      if (notify_item) {
        last_preference_ = notify_item->preference;
        if (notify_item->exe_name) {
          last_exe_name_ = notify_item->exe_name;
        }
      }
      return set_preference_hr_;
    }

    IFACEMETHODIMP EnableAutoTray(BOOL enabled) override { return E_NOTIMPL; }
    IFACEMETHODIMP DoAction(BOOL) override { return E_NOTIMPL; }

   private:
    ~FakeTrayNotify() override = default;

    HRESULT register_hr_ = S_OK;
    HRESULT unregister_hr_ = S_OK;
    HRESULT set_preference_hr_ = S_OK;
    ULONG callback_id_to_return_ = 0;

    bool invoke_notify_ = false;
    std::wstring notify_exe_name_;
    HWND notify_hwnd_ = nullptr;
    UINT notify_icon_id_ = 0;
    DWORD notify_preference_ = PREFERENCE_SHOW_WHEN_ACTIVE;

    Microsoft::WRL::ComPtr<INotificationCB> registered_callback_;
    int register_calls_ = 0;
    int unregister_calls_ = 0;
    std::optional<ULONG> unregistered_callback_id_;
    int set_preference_calls_ = 0;
    std::optional<DWORD> last_preference_;
    std::optional<std::wstring> last_exe_name_;
  };

  class TestStatusTrayStateChangerWin : public StatusTrayStateChangerWin {
   public:
    TestStatusTrayStateChangerWin(
        UINT icon_id,
        HWND window,
        Microsoft::WRL::ComPtr<FakeTrayNotify> fake_tray_notify)
        : StatusTrayStateChangerWin(icon_id, window),
          fake_tray_notify_(std::move(fake_tray_notify)) {}

    const std::wstring& file_name() const { return file_name_; }
    bool has_pending_notify_item() const { return notify_item_ != nullptr; }

    void SetTrayNotify(
        Microsoft::WRL::ComPtr<StatusTrayStateChangerWin::ITrayNotifyWin8>
            tray_notify) {
      tray_notify_ = std::move(tray_notify);
    }

    std::unique_ptr<NOTIFYITEM> CallRegisterCallback() {
      return RegisterCallback();
    }

    void CallSendNotifyItemUpdate(std::unique_ptr<NOTIFYITEM> notify_item) {
      SendNotifyItemUpdate(std::move(notify_item));
    }

   private:
    ~TestStatusTrayStateChangerWin() override = default;

    bool CreateTrayNotify() override {
      tray_notify_ = fake_tray_notify_;
      return tray_notify_ != nullptr;
    }

    Microsoft::WRL::ComPtr<FakeTrayNotify> fake_tray_notify_;
  };
};

TEST_F(StatusTrayStateChangerWinUnitTest,
       EnsureTrayIconVisiblePassesCallbackIdByValueAndReleasesRef) {
  constexpr ULONG kCallbackId = 0x12345678UL;
  auto fake_tray = Microsoft::WRL::Make<FakeTrayNotify>();
  fake_tray->set_callback_id_to_return(kCallbackId);

  auto changer = Microsoft::WRL::Make<TestStatusTrayStateChangerWin>(
      kTestIconId, TestHwnd(), fake_tray);
  fake_tray->ConfigureNotify(changer->file_name(), TestHwnd(), kTestIconId,
                             PREFERENCE_SHOW_WHEN_ACTIVE);

  changer->EnsureTrayIconVisible();

  EXPECT_EQ(fake_tray->register_calls(), 1);
  EXPECT_EQ(fake_tray->unregister_calls(), 1);
  EXPECT_EQ(fake_tray->unregistered_callback_id(), kCallbackId);
  EXPECT_FALSE(fake_tray->has_registered_callback());
  EXPECT_EQ(fake_tray->set_preference_calls(), 1);
  EXPECT_EQ(fake_tray->last_preference(),
            static_cast<DWORD>(PREFERENCE_SHOW_ALWAYS));
  EXPECT_EQ(fake_tray->last_exe_name(), changer->file_name());
  // Verify COM release during UnregisterCallback() left the caller's single
  // ComPtr reference intact.
  changer->AddRef();
  EXPECT_EQ(changer->Release(), 1u);
}

TEST_F(StatusTrayStateChangerWinUnitTest,
       RegisterCallbackFailureSkipsUnregisterAndResetsNotifyItem) {
  auto fake_tray = Microsoft::WRL::Make<FakeTrayNotify>();
  fake_tray->set_callback_id_to_return(42UL);
  fake_tray->set_register_hr(E_FAIL);

  auto changer = Microsoft::WRL::Make<TestStatusTrayStateChangerWin>(
      kTestIconId, TestHwnd(), fake_tray);
  // Populate `notify_item_` during the failing call to verify it is cleared.
  fake_tray->ConfigureNotify(changer->file_name(), TestHwnd(), kTestIconId,
                             PREFERENCE_SHOW_WHEN_ACTIVE);

  changer->EnsureTrayIconVisible();

  EXPECT_EQ(fake_tray->register_calls(), 1);
  EXPECT_EQ(fake_tray->unregister_calls(), 0);
  EXPECT_EQ(fake_tray->set_preference_calls(), 0);
  EXPECT_FALSE(changer->has_pending_notify_item());

  // A subsequent direct RegisterCallback() also returns nullptr cleanly.
  EXPECT_EQ(changer->CallRegisterCallback(), nullptr);
  EXPECT_EQ(fake_tray->register_calls(), 2);
  EXPECT_EQ(fake_tray->unregister_calls(), 0);
  EXPECT_FALSE(changer->has_pending_notify_item());
}

TEST_F(StatusTrayStateChangerWinUnitTest,
       EnsureTrayIconVisibleRespectsShowNeverAndShowAlways) {
  for (DWORD preference : {PREFERENCE_SHOW_NEVER, PREFERENCE_SHOW_ALWAYS}) {
    SCOPED_TRACE(preference);
    auto fake_tray = Microsoft::WRL::Make<FakeTrayNotify>();
    fake_tray->set_callback_id_to_return(99UL);

    auto changer = Microsoft::WRL::Make<TestStatusTrayStateChangerWin>(
        kTestIconId, TestHwnd(), fake_tray);
    fake_tray->ConfigureNotify(changer->file_name(), TestHwnd(), kTestIconId,
                               preference);

    changer->EnsureTrayIconVisible();

    EXPECT_EQ(fake_tray->register_calls(), 1);
    EXPECT_EQ(fake_tray->unregister_calls(), 1);
    EXPECT_EQ(fake_tray->unregistered_callback_id(), 99UL);
    EXPECT_EQ(fake_tray->set_preference_calls(), 0);
  }
}

TEST_F(StatusTrayStateChangerWinUnitTest,
       SendNotifyItemUpdateHandlesNullAndFailure) {
  auto fake_tray = Microsoft::WRL::Make<FakeTrayNotify>();
  auto changer = Microsoft::WRL::Make<TestStatusTrayStateChangerWin>(
      kTestIconId, TestHwnd(), fake_tray);

  // Null `tray_notify_` safely no-ops.
  auto item = std::make_unique<NOTIFYITEM>();
  item->preference = PREFERENCE_SHOW_ALWAYS;
  changer->CallSendNotifyItemUpdate(std::move(item));
  EXPECT_EQ(fake_tray->set_preference_calls(), 0);

  // Null `notify_item` with non-null `tray_notify_` safely no-ops.
  changer->SetTrayNotify(fake_tray);
  changer->CallSendNotifyItemUpdate(nullptr);
  EXPECT_EQ(fake_tray->set_preference_calls(), 0);

  // Failed SetPreference() is handled gracefully.
  fake_tray->set_set_preference_hr(E_FAIL);
  auto failing_item = std::make_unique<NOTIFYITEM>();
  failing_item->preference = PREFERENCE_SHOW_ALWAYS;
  changer->CallSendNotifyItemUpdate(std::move(failing_item));
  EXPECT_EQ(fake_tray->set_preference_calls(), 1);
  EXPECT_EQ(fake_tray->last_preference(),
            static_cast<DWORD>(PREFERENCE_SHOW_ALWAYS));
}

TEST_F(StatusTrayStateChangerWinUnitTest,
       EnsureTrayIconVisibleHandlesCreateTrayNotifyFailure) {
  auto changer = Microsoft::WRL::Make<TestStatusTrayStateChangerWin>(
      kTestIconId, TestHwnd(), nullptr);

  changer->EnsureTrayIconVisible();

  EXPECT_FALSE(changer->has_pending_notify_item());
}

TEST_F(StatusTrayStateChangerWinUnitTest,
       EnsureTrayIconVisibleHandlesNoMatchingTrayItem) {
  constexpr ULONG kCallbackId = 0x55UL;

  // Case 1: RegisterCallback() succeeds without invoking Notify().
  {
    auto fake_tray = Microsoft::WRL::Make<FakeTrayNotify>();
    fake_tray->set_callback_id_to_return(kCallbackId);
    auto changer = Microsoft::WRL::Make<TestStatusTrayStateChangerWin>(
        kTestIconId, TestHwnd(), fake_tray);

    changer->EnsureTrayIconVisible();

    EXPECT_EQ(fake_tray->register_calls(), 1);
    EXPECT_EQ(fake_tray->unregister_calls(), 1);
    EXPECT_EQ(fake_tray->unregistered_callback_id(), kCallbackId);
    EXPECT_EQ(fake_tray->set_preference_calls(), 0);
    EXPECT_FALSE(changer->has_pending_notify_item());
  }

  // Case 2: Notify() reports a non-matching icon ID.
  {
    auto fake_tray = Microsoft::WRL::Make<FakeTrayNotify>();
    fake_tray->set_callback_id_to_return(kCallbackId);
    auto changer = Microsoft::WRL::Make<TestStatusTrayStateChangerWin>(
        kTestIconId, TestHwnd(), fake_tray);
    fake_tray->ConfigureNotify(changer->file_name(), TestHwnd(),
                               kTestIconId + 1, PREFERENCE_SHOW_WHEN_ACTIVE);

    changer->EnsureTrayIconVisible();

    EXPECT_EQ(fake_tray->register_calls(), 1);
    EXPECT_EQ(fake_tray->unregister_calls(), 1);
    EXPECT_EQ(fake_tray->unregistered_callback_id(), kCallbackId);
    EXPECT_EQ(fake_tray->set_preference_calls(), 0);
    EXPECT_FALSE(changer->has_pending_notify_item());
  }
}

TEST_F(StatusTrayStateChangerWinUnitTest,
       UnregisterCallbackFailureStillUpdatesPreferenceAndIgnoresLateNotify) {
  constexpr ULONG kCallbackId = 0x77UL;
  auto fake_tray = Microsoft::WRL::Make<FakeTrayNotify>();
  fake_tray->set_callback_id_to_return(kCallbackId);
  fake_tray->set_unregister_hr(E_FAIL);

  auto changer = Microsoft::WRL::Make<TestStatusTrayStateChangerWin>(
      kTestIconId, TestHwnd(), fake_tray);
  fake_tray->ConfigureNotify(changer->file_name(), TestHwnd(), kTestIconId,
                             PREFERENCE_SHOW_WHEN_ACTIVE);

  changer->EnsureTrayIconVisible();

  EXPECT_EQ(fake_tray->register_calls(), 1);
  EXPECT_EQ(fake_tray->unregister_calls(), 1);
  EXPECT_EQ(fake_tray->unregistered_callback_id(), kCallbackId);
  EXPECT_TRUE(fake_tray->has_registered_callback());
  EXPECT_EQ(fake_tray->set_preference_calls(), 1);
  EXPECT_EQ(fake_tray->last_preference(),
            static_cast<DWORD>(PREFERENCE_SHOW_ALWAYS));
  EXPECT_EQ(fake_tray->last_exe_name(), changer->file_name());

  // A late Notify() delivered after UnregisterCallback() failed must be
  // ignored so `notify_item_` stays empty for any subsequent call.
  EXPECT_EQ(fake_tray->InvokeRegisteredNotify(changer->file_name(), TestHwnd(),
                                              kTestIconId,
                                              PREFERENCE_SHOW_WHEN_ACTIVE),
            S_OK);
  EXPECT_FALSE(changer->has_pending_notify_item());

  // A subsequent EnsureTrayIconVisible() call succeeds without tripping
  // CHECK(!notify_item_).
  fake_tray->set_unregister_hr(S_OK);
  changer->EnsureTrayIconVisible();
  EXPECT_EQ(fake_tray->register_calls(), 2);
  EXPECT_EQ(fake_tray->unregister_calls(), 2);
  EXPECT_FALSE(fake_tray->has_registered_callback());
  EXPECT_EQ(fake_tray->set_preference_calls(), 2);
}
