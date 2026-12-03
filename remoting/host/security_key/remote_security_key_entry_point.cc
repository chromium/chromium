// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/host/host_entry_point_buildflags.h"
#include "remoting/host/security_key/remote_security_key_main.h"

#if BUILDFLAG(REMOTING_USE_HOST_ENTRY_POINT)
#include "remoting/host/host_main.h"

// In order to be really small the app doesn't link against the CRT.
void HostEntryPoint() {
  remoting::RunHostMainAndExit(&remoting::RemoteSecurityKeyMain);
}
#else
int main(int argc, char** argv) {
  return remoting::RemoteSecurityKeyMain(argc, argv);
}
#endif
