// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/metrics/machine_id_provider.h"

#include <windows.h>

#include <stdint.h>
#include <winioctl.h>

#include <algorithm>
#include <cstddef>
#include <vector>

#include "base/base_paths.h"
#include "base/containers/span.h"
#include "base/files/file_path.h"
#include "base/notreached.h"
#include "base/path_service.h"
#include "base/strings/string_view_util.h"
#include "base/threading/scoped_blocking_call.h"
#include "base/win/scoped_handle.h"

namespace metrics {
namespace {

// Upper bound on the descriptor buffer size to guard against anomalous drivers.
constexpr DWORD kMaxDescriptorSize = 65536;

// Minimum valid offset for trailing string data in STORAGE_DEVICE_DESCRIPTOR.
// Using the offset of `RawDeviceProperties` (rather than `sizeof`) avoids
// rejecting valid drivers that place strings inside the tail padding when
// `RawPropertiesLength == 0`, while still rejecting 0 (no serial number) and
// all fixed header fields.
constexpr DWORD kMinSerialNumberOffset =
    offsetof(STORAGE_DEVICE_DESCRIPTOR, RawDeviceProperties);

std::string ParseSerialNumber(base::span<const uint8_t> buffer) {
  if (buffer.size() < sizeof(STORAGE_DEVICE_DESCRIPTOR)) {
    return std::string();
  }

  STORAGE_DEVICE_DESCRIPTOR device_descriptor;
  base::byte_span_from_ref(base::allow_nonunique_obj, device_descriptor)
      .copy_from(buffer.first<sizeof(device_descriptor)>());

  // The serial number is stored in `buffer` as a null-terminated string
  // starting at `SerialNumberOffset`. Per STORAGE_DEVICE_DESCRIPTOR docs, an
  // offset of 0 indicates no serial number is available, and any offset smaller
  // than `kMinSerialNumberOffset` points into the fixed descriptor header.
  const DWORD offset = device_descriptor.SerialNumberOffset;
  if (offset < kMinSerialNumberOffset || offset >= buffer.size()) {
    return std::string();
  }

  // Make sure that the null-terminator exists within the returned bytes.
  const base::span<const uint8_t> serial_span = buffer.subspan(offset);
  const auto null_location = std::ranges::find(serial_span, 0);
  if (null_location == serial_span.end()) {
    return std::string();
  }

  const size_t length =
      static_cast<size_t>(null_location - serial_span.begin());
  return std::string(base::as_string_view(serial_span.first(length)));
}

}  // namespace

MachineIdProvider::MachineIdProvider() = default;

MachineIdProvider::~MachineIdProvider() = default;

bool MachineIdProvider::HasId() const {
  return true;
}

// static
std::string MachineIdProvider::ParseSerialNumberForTesting(
    base::span<const uint8_t> buffer) {
  return ParseSerialNumber(buffer);
}

// On windows, the machine id is based on the serial number of the drive Chrome
// is running from.
std::string MachineIdProvider::GetMachineId() const {
  base::ScopedBlockingCall scoped_blocking_call(FROM_HERE,
                                                base::BlockingType::MAY_BLOCK);

  // Use the program's path to get the drive used for the machine id. This means
  // that whenever the underlying drive changes, it's considered a new machine.
  // This is fine as we do not support migrating Chrome installs to new drives.
  base::FilePath executable_path;

  CHECK(base::PathService::Get(base::FILE_EXE, &executable_path));

  std::vector<base::FilePath::StringType> path_components =
      executable_path.GetComponents();
  CHECK(!path_components.empty());
  base::FilePath::StringType drive_name = L"\\\\.\\" + path_components[0];

  base::win::ScopedHandle drive_handle(
      CreateFile(drive_name.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE,
                 nullptr, OPEN_EXISTING, 0, nullptr));
  if (!drive_handle.is_valid()) {
    return std::string();
  }

  STORAGE_PROPERTY_QUERY query = {};
  query.PropertyId = StorageDeviceProperty;
  query.QueryType = PropertyStandardQuery;

  // Perform an initial query to get the number of bytes being returned.
  DWORD bytes_returned = 0;
  STORAGE_DESCRIPTOR_HEADER header = {};
  BOOL status = DeviceIoControl(drive_handle.Get(),
                                IOCTL_STORAGE_QUERY_PROPERTY, &query,
                                sizeof(query), &header, sizeof(header),
                                &bytes_returned, nullptr);

  // Some drivers might return an unexpectedly small or large size (e.g., 0 or
  // 8 bytes, or an unbounded allocation size). Ensure the returned header is
  // complete and `header.Size` is large enough to contain the descriptor
  // structure while bounded by `kMaxDescriptorSize`.
  if (!status || bytes_returned < sizeof(header) ||
      header.Size < sizeof(STORAGE_DEVICE_DESCRIPTOR) ||
      header.Size > kMaxDescriptorSize) {
    return std::string();
  }

  // Query for the actual serial number.
  std::vector<uint8_t> output_buf(header.Size);
  bytes_returned = 0;
  status = DeviceIoControl(drive_handle.Get(), IOCTL_STORAGE_QUERY_PROPERTY,
                           &query, sizeof(query), output_buf.data(),
                           static_cast<DWORD>(output_buf.size()),
                           &bytes_returned, nullptr);

  if (!status || bytes_returned < sizeof(STORAGE_DEVICE_DESCRIPTOR) ||
      bytes_returned > output_buf.size()) {
    return std::string();
  }

  return ParseSerialNumber(base::span(output_buf).first(bytes_returned));
}
}  //  namespace metrics
