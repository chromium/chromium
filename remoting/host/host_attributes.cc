// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/host/host_attributes.h"

#include <string>
#include <type_traits>
#include <vector>

#include "base/check.h"
#include "build/branding_buildflags.h"
#include "build/build_config.h"

#if BUILDFLAG(IS_WIN)
#include "remoting/host/win/evaluate_3d_display_mode.h"
#include "remoting/host/win/evaluate_d3d.h"
#endif

#if BUILDFLAG(IS_LINUX)
#include <memory>
#include <string_view>

#include "base/logging.h"
#include "base/no_destructor.h"
#include "base/strings/strcat.h"
#include "base/synchronization/lock.h"
#include "base/thread_annotations.h"
#include "base/types/expected.h"
#include "remoting/base/logging.h"
#include "remoting/base/username.h"
#include "remoting/host/linux/host_type_environment.h"
#include "remoting/host/linux/host_types.h"
#endif  // BUILDFLAG(IS_LINUX)

namespace remoting {

namespace {

struct Attribute {
  const char* name;
  bool (*get_value_func)();
};

inline constexpr bool IsDebug() {
#if defined(NDEBUG)
  return false;
#else
  return true;
#endif
}

inline constexpr bool IsChromeBranded() {
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  return true;
#elif BUILDFLAG(CHROMIUM_BRANDING)
  return false;
#else
#error Only Chrome and Chromium brands are supported.
#endif
}

inline constexpr bool IsChromiumBranded() {
  return !IsChromeBranded();
}

inline constexpr bool IsOfficialBuild() {
#if defined(OFFICIAL_BUILD)
  return true;
#else
  return false;
#endif
}

inline constexpr bool IsNonOfficialBuild() {
  return !IsOfficialBuild();
}

bool IsMultiProcessHost() {
#if BUILDFLAG(IS_WIN)
  return true;
#elif BUILDFLAG(IS_LINUX)
  // The Linux host is multi-process only when GetHostAttributes() is called in
  // the network process, which is run as the CRD network user.
  return GetUsername() == GetNetworkProcessUsername();
#else
  return false;
#endif
}

// By using std::size() macro in base/macros.h, it's illegal to have empty
// arrays.
//
// error: no matching function for call to 'ArraySizeHelper'
// note: candidate template ignored: substitution failure
// [with T = const remoting::StaticAttribute, N = 0]:
// zero-length arrays are not permitted in C++.
//
// So we need IsDebug() function, and "Debug-Build" Attribute.

static constexpr Attribute kAttributes[] = {
    {"Debug-Build", &IsDebug},
    {"ChromeBrand", &IsChromeBranded},
    {"ChromiumBrand", &IsChromiumBranded},
    {"OfficialBuild", &IsOfficialBuild},
    {"NonOfficialBuild", &IsNonOfficialBuild},
    {"MultiProcessHost", &IsMultiProcessHost},
};

#if BUILDFLAG(IS_LINUX)
struct HostTypeAttributeState {
  base::Lock lock;
  std::string host_type GUARDED_BY(lock);
};

HostTypeAttributeState& GetHostTypeAttributeState() {
  static base::NoDestructor<HostTypeAttributeState> state;
  return *state;
}

void InitializeLinuxHostTypeAttribute(bool multi_process,
                                      const HostTypeEnvironment& env) {
  base::expected<const HostType*, std::string> host_type =
      HostType::GetRunning(multi_process, env);
  auto& state = GetHostTypeAttributeState();
  if (host_type.has_value()) {
    // Cached once at startup to avoid blocking I/O on
    // ChromotingNetworkThread. Manual edits to host_type.json without
    // restarting the service are not reflected until restart, matching the
    // running daemon's fixed backend.
    CHECK(*host_type);
    std::string_view name = (*host_type)->name();
    DCHECK(!name.empty());
    DCHECK(!name.contains(','));
    DCHECK(!name.contains('='));
    HOST_LOG << "Running host type: " << name;
    base::AutoLock auto_lock(state.lock);
    state.host_type = std::string(name);
  } else {
    // Rare misconfiguration (e.g. corrupt/unreadable host_type.json or
    // mismatch with multi-process mode): keep running and omit HostType=...
    // rather than failing startup. Restarting the service after fixing the
    // file picks up the updated host type.
    LOG(WARNING) << "Failed to determine running host type: "
                 << host_type.error();
    base::AutoLock auto_lock(state.lock);
    state.host_type.clear();
  }
}
#endif  // BUILDFLAG(IS_LINUX)

}  // namespace

std::vector<std::string> GetHostAttributes() {
  std::vector<std::string> result;
  for (const auto& attribute : kAttributes) {
    if (attribute.get_value_func()) {
      result.push_back(attribute.name);
    }
  }
#if BUILDFLAG(IS_WIN)
  GetD3DCapabilities(&result);
  result.push_back("Win10+");
#endif
#if BUILDFLAG(IS_LINUX)
  {
    auto& state = GetHostTypeAttributeState();
    base::AutoLock auto_lock(state.lock);
    if (!state.host_type.empty()) {
      result.push_back(base::StrCat({"HostType=", state.host_type}));
    }
  }
#endif  // BUILDFLAG(IS_LINUX)

  for (const auto& token : result) {
    DCHECK(!token.empty());
    DCHECK(!token.contains(','));
  }

  return result;
}

void InitializeMe2MeHostAttributes(bool multi_process) {
#if BUILDFLAG(IS_LINUX)
  InitializeLinuxHostTypeAttribute(multi_process,
                                   *HostTypeEnvironment::Create());
#endif  // BUILDFLAG(IS_LINUX)
}

#if BUILDFLAG(IS_LINUX)
void InitializeMe2MeHostAttributesForTesting(bool multi_process,
                                             const HostTypeEnvironment& env) {
  InitializeLinuxHostTypeAttribute(multi_process, env);
}

void ResetHostAttributesForTesting() {
  auto& state = GetHostTypeAttributeState();
  base::AutoLock auto_lock(state.lock);
  state.host_type.clear();
}
#endif  // BUILDFLAG(IS_LINUX)

}  // namespace remoting
