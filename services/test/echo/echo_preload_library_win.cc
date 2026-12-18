// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// This is a small file to make a loadable dll for the echo service tests.
#include <windows.h>

#include <winver.h>

extern "C" {
BOOL WINAPI DllMain(PVOID h, DWORD reason, PVOID reserved) {
  return true;
}

BOOL FnCallsDelayloadFn() {
  // Calls version.GetFileVersionInfoSizeW() which is delayloaded but in a
  // library already in utility processes.
  // This call should happen, we don't actually care about the return.
  DWORD handle = 0;
  if (::GetFileVersionInfoSizeW(L"", &handle) != 0) {
    return false;
  }
  return true;
}
}  // extern "C"
