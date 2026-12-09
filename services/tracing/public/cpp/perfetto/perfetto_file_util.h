// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef SERVICES_TRACING_PUBLIC_CPP_PERFETTO_PERFETTO_FILE_UTIL_H_
#define SERVICES_TRACING_PUBLIC_CPP_PERFETTO_PERFETTO_FILE_UTIL_H_

#include "base/component_export.h"
#include "base/files/file.h"
#include "third_party/perfetto/include/perfetto/ext/base/scoped_file.h"

namespace tracing {

// Perfetto writes a trace through a file descriptor
// (TraceConfig::write_into_file), but base::File and Mojo carry a platform
// file. On Windows these functions convert between a HANDLE and a C runtime
// file descriptor; elsewhere the platform file is the descriptor. Both take
// ownership of their argument and return an invalid object on failure.
COMPONENT_EXPORT(TRACING_CPP)
perfetto::base::ScopedFile ToPerfettoScopedFile(base::File file);

COMPONENT_EXPORT(TRACING_CPP)
base::File FromPerfettoScopedFile(perfetto::base::ScopedFile file);

}  // namespace tracing

#endif  // SERVICES_TRACING_PUBLIC_CPP_PERFETTO_PERFETTO_FILE_UTIL_H_
