// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_WINDOWS_SERVICES_SERVICE_PROGRAM_SERVICE_PROGRAM_MAIN_H_
#define CHROME_WINDOWS_SERVICES_SERVICE_PROGRAM_SERVICE_PROGRAM_MAIN_H_

class ServiceDelegate;

// The main program entrypoint for a Windows service. Service executables must
// call this from their wWinMain function, providing it with a custom delegate.
// Terminates the process directly with the service's exit code once the service
// has stopped, or returns an exit code on early exit (e.g., startup failure or
// running as a crashpad handler).
int ServiceProgramMain(ServiceDelegate& delegate);

#endif  // CHROME_WINDOWS_SERVICES_SERVICE_PROGRAM_SERVICE_PROGRAM_MAIN_H_
