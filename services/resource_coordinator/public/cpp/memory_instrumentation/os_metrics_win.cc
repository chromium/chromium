// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.


#include "services/resource_coordinator/public/cpp/memory_instrumentation/os_metrics.h"

#include <tchar.h>
#include <windows.h>

#include <psapi.h>

#include "base/check.h"
#include "base/numerics/safe_conversions.h"
#include "base/process/process.h"
#include "base/strings/stringprintf.h"
#include "base/strings/sys_string_conversions.h"
#include "base/win/pe_image.h"
#include "base/win/win_util.h"

namespace memory_instrumentation {

namespace {

// Gets the unique build ID for a module. Windows build IDs are created by a
// concatenation of a GUID and AGE fields found in the headers of a module. The
// GUID is stored in the first 16 bytes and the AGE is stored in the last 4
// bytes. Returns the empty string if the function fails to get the build ID.
std::string MakeDebugID(const GUID& guid, DWORD age) {
  return base::StringPrintf("%08lX%04X%04X%02X%02X%02X%02X%02X%02X%02X%02X%ld",
                            guid.Data1, guid.Data2, guid.Data3, guid.Data4[0],
                            guid.Data4[1], guid.Data4[2], guid.Data4[3],
                            guid.Data4[4], guid.Data4[5], guid.Data4[6],
                            guid.Data4[7], age);
}

}  // namespace

// static
bool OSMetrics::FillOSMemoryDump(base::ProcessHandle handle,
                                 const MemDumpFlagSet& flags,
                                 mojom::RawOSMemDump* dump) {
  auto info = GetMemoryInfo(handle);
  if (!info.has_value()) {
    return false;
  }

  dump->platform_private_footprint->private_bytes = info->private_bytes;
  dump->resident_set_kb =
      base::saturated_cast<uint32_t>(info->resident_set_bytes / 1024);
  return true;
}

// static
std::vector<mojom::VmRegionPtr> OSMetrics::GetProcessMemoryMaps(
    base::ProcessHandle handle) {
  const base::ProcessHandle current_process = ::GetCurrentProcess();
  // TODO(crbug.com/590505182): This function currently supports only the
  // current process. Add support for other processes if needed.
  CHECK(handle == base::kNullProcessHandle || handle == current_process ||
        ::GetProcessId(handle) == ::GetCurrentProcessId());

  std::vector<mojom::VmRegionPtr> maps;
  std::vector<HMODULE> modules;
  if (!base::win::GetLoadedModulesSnapshot(current_process, &modules)) {
    return maps;
  }

  maps.reserve(modules.size());

  // Query the base address for each module, and attach it to the dump.
  for (HMODULE module : modules) {
    wchar_t module_name[MAX_PATH];
    if (!::GetModuleFileName(module, module_name, MAX_PATH)) {
      continue;
    }

    MODULEINFO module_info;
    if (!::GetModuleInformation(current_process, module, &module_info,
                                sizeof(MODULEINFO))) {
      continue;
    }
    mojom::VmRegionPtr region = mojom::VmRegion::New();
    region->size_in_bytes = module_info.SizeOfImage;
    region->mapped_file = base::SysWideToNativeMB(module_name);
    region->start_address = reinterpret_cast<uint64_t>(module_info.lpBaseOfDll);

    // The PE header field |TimeDateStamp| is required to build the PE code
    // identifier which is used as a key to query symbols servers.
    base::win::PEImage pe_image(module_info.lpBaseOfDll);
    region->module_timestamp =
        pe_image.GetNTHeaders()->FileHeader.TimeDateStamp;

    GUID module_guid;
    DWORD module_age;
    const char* pdb_file = nullptr;
    size_t pdb_file_length = 0;
    if (pe_image.GetDebugId(&module_guid, &module_age, &pdb_file,
                            &pdb_file_length)) {
      region->module_debugid = MakeDebugID(module_guid, module_age);
      region->module_debug_path.assign(pdb_file, pdb_file_length);
    }

    maps.push_back(std::move(region));
  }
  return maps;
}

}  // namespace memory_instrumentation
