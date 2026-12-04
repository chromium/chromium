// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/host/host_window.h"

#include <atomic>

#include "base/functional/bind.h"
#include "build/build_config.h"

#if BUILDFLAG(IS_WIN)
#include "base/win/windows_version.h"
#endif  // BUILDFLAG(IS_WIN)

#if BUILDFLAG(IS_MAC)
#include "base/mac/mac_util.h"
#endif  // BUILDFLAG(IS_MAC)

namespace remoting {

namespace {

enum class CaptureExclusionOverride {
  kUnset,
  kUnsupported,
  kSupported,
};

constinit std::atomic<CaptureExclusionOverride>
    g_capture_exclusion_supported_for_testing{CaptureExclusionOverride::kUnset};

}  // namespace

HostWindow::~HostWindow() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

// static
bool HostWindow::IsCaptureExclusionSupported() {
  switch (g_capture_exclusion_supported_for_testing.load(
      std::memory_order_acquire)) {
    case CaptureExclusionOverride::kSupported:
      return true;
    case CaptureExclusionOverride::kUnsupported:
      return false;
    case CaptureExclusionOverride::kUnset:
      break;
  }
#if BUILDFLAG(IS_WIN)
  // Excluding a host-owned window from capture uses `WDA_EXCLUDEFROMCAPTURE`,
  // which requires Windows 10 version 2004 (build 19041).
  return base::win::GetVersion() >= base::win::Version::WIN10_20H1;
#elif BUILDFLAG(IS_MAC)
  // Excluding host-owned windows from capture requires ScreenCaptureKit
  // (`ScreenCapturerSckAvailable()`), which requires macOS 14.0 or later.
  return base::mac::MacOSMajorVersion() >= 14;
#else
  return false;
#endif
}

// static
base::ScopedClosureRunner HostWindow::SetCaptureExclusionSupportedForTesting(
    bool supported) {
  CaptureExclusionOverride previous =
      g_capture_exclusion_supported_for_testing.exchange(
          supported ? CaptureExclusionOverride::kSupported
                    : CaptureExclusionOverride::kUnsupported,
          std::memory_order_acq_rel);
  return base::ScopedClosureRunner(base::BindOnce(
      [](CaptureExclusionOverride prev) {
        g_capture_exclusion_supported_for_testing.store(
            prev, std::memory_order_release);
      },
      previous));
}

}  // namespace remoting
