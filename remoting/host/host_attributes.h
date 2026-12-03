// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef REMOTING_HOST_HOST_ATTRIBUTES_H_
#define REMOTING_HOST_HOST_ATTRIBUTES_H_

#include <string>
#include <vector>

#include "build/build_config.h"

namespace remoting {

// Returns the list of host attribute tokens for the current process/system.
// Tokens may be boolean flags (e.g. "MultiProcessHost") or "Key=Value" string
// attributes (e.g. "HostType=auto-session"). Each token is non-empty and
// contains no ','. The result may vary if any system configurations change, so
// consumers should not cache the result.
// This function is thread-safe.
// Note, this is not a cheap call on Windows: it spawns a new process to
// retrieve some of the attributes.
std::vector<std::string> GetHostAttributes();

// Initializes startup-cached host attributes for a Me2Me host (such as the
// Linux `HostType=<type>` attribute). Must not be called by It2Me hosts.
// Should be called once during Me2Me host startup before serving sessions
// (performs blocking file I/O on Linux when `multi_process` is true).
// No-op on platforms without startup-cached Me2Me host attributes.
// Thread-safe.
void InitializeMe2MeHostAttributes(bool multi_process);

#if BUILDFLAG(IS_LINUX)
class HostTypeEnvironment;

// Test-only overload of InitializeMe2MeHostAttributes() that uses `env` instead
// of the real system environment. Thread-safe.
void InitializeMe2MeHostAttributesForTesting(bool multi_process,
                                             const HostTypeEnvironment& env);

// Clears any startup-cached host attributes. Thread-safe.
void ResetHostAttributesForTesting();
#endif  // BUILDFLAG(IS_LINUX)

}  // namespace remoting

#endif  // REMOTING_HOST_HOST_ATTRIBUTES_H_
