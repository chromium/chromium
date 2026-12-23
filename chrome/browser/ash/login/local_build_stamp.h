// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ASH_LOGIN_LOCAL_BUILD_STAMP_H_
#define CHROME_BROWSER_ASH_LOGIN_LOCAL_BUILD_STAMP_H_

#include <string>
#include <string_view>

#include "base/time/time.h"

namespace ash {

// The local build stamp is one line of text that describes a local developer
// build, for example
//
//   Local build: 2026-12-02 10:41 UTC | my-host | 0123456789ab (my-branch)
//
// It is shown with the system info on the OOBE, login and lock screens in
// builds that set the GN arg `enable_local_build_stamp`. The text is for
// developers and is not localized.
//
// The functions below are compiled in every build, so that they keep building
// and stay tested. Only builds with the GN arg call them outside of tests.

// Returns the local build stamp of the running binary. `source` says where the
// build comes from: the build machine, the commit and the branch. The time is
// when the binary was linked, which is the modification time of its file, so
// this must be called where blocking is allowed.
std::string ReadLocalBuildStamp(const std::string& source);

// Returns the local build stamp for a binary that was linked at `link_time`. A
// null `link_time` means that the time is not known.
std::string FormatLocalBuildStamp(base::Time link_time,
                                  std::string_view source);

}  // namespace ash

#endif  // CHROME_BROWSER_ASH_LOGIN_LOCAL_BUILD_STAMP_H_
