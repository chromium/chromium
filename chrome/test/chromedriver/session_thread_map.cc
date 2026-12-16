// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/test/chromedriver/session_thread_map.h"

SessionThreadInfo::SessionThreadInfo(const std::string& name, bool w3c_mode)
    : thread_(name),
      w3c_mode_(w3c_mode),
      abort_controller_(base::MakeRefCounted<SessionAbortController>()) {}

SessionThreadInfo::~SessionThreadInfo() = default;
