// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_PASSWORD_MANAGER_PASSWORD_CHANGE_MOCK_PASSWORD_CHANGE_ACTUATOR_H_
#define CHROME_BROWSER_PASSWORD_MANAGER_PASSWORD_CHANGE_MOCK_PASSWORD_CHANGE_ACTUATOR_H_

#include "base/memory/weak_ptr.h"
#include "chrome/browser/password_manager/password_change/password_change_actuator.h"
#include "testing/gmock/include/gmock/gmock.h"

namespace content {
class WebContents;
}

namespace password_manager {
class PasswordFormManager;
}

class MockPasswordChangeActuator : public PasswordChangeActuator {
 public:
  MockPasswordChangeActuator();
  MockPasswordChangeActuator(const MockPasswordChangeActuator&) = delete;
  MockPasswordChangeActuator& operator=(const MockPasswordChangeActuator&) =
      delete;
  ~MockPasswordChangeActuator() override;

  // PasswordChangeActuator:
  MOCK_METHOD(void, Start, (), (override));
  MOCK_METHOD(void, Cancel, (), (override));
  MOCK_METHOD(content::WebContents*,
              GetExecutorWebContents,
              (),
              (const, override));
  MOCK_METHOD(void, OpenPasswordChangeTab, (content::WebContents*), (override));
  MOCK_METHOD(NewPasswordResult,
              GetOrGenerateNewPassword,
              (password_manager::PasswordFormManager*),
              (override));
  MOCK_METHOD(void, AddObserver, (Observer*), (override));
  MOCK_METHOD(void, RemoveObserver, (Observer*), (override));

  base::WeakPtr<MockPasswordChangeActuator> GetWeakPtr();

 private:
  base::WeakPtrFactory<MockPasswordChangeActuator> weak_ptr_factory_{this};
};

#endif  // CHROME_BROWSER_PASSWORD_MANAGER_PASSWORD_CHANGE_MOCK_PASSWORD_CHANGE_ACTUATOR_H_
