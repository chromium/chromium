// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/password_manager/password_change/mock_password_change_actuator.h"

#include "base/memory/weak_ptr.h"

MockPasswordChangeActuator::MockPasswordChangeActuator() = default;
MockPasswordChangeActuator::~MockPasswordChangeActuator() = default;

base::WeakPtr<MockPasswordChangeActuator>
MockPasswordChangeActuator::GetWeakPtr() {
  return weak_ptr_factory_.GetWeakPtr();
}
