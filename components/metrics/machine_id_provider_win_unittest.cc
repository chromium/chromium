// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/metrics/machine_id_provider.h"

#include <windows.h>

#include <stdint.h>
#include <winioctl.h>

#include <cstddef>
#include <string_view>
#include <vector>

#include "base/containers/span.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace metrics {
namespace {

std::vector<uint8_t> BuildDescriptorBuffer(DWORD serial_offset,
                                           std::string_view payload) {
  STORAGE_DEVICE_DESCRIPTOR descriptor = {};
  descriptor.Version = sizeof(STORAGE_DEVICE_DESCRIPTOR);
  descriptor.Size =
      static_cast<DWORD>(sizeof(STORAGE_DEVICE_DESCRIPTOR) + payload.size());
  descriptor.SerialNumberOffset = serial_offset;

  std::vector<uint8_t> buffer(sizeof(STORAGE_DEVICE_DESCRIPTOR) +
                              payload.size());
  base::span<uint8_t> buf_span(buffer);
  buf_span.first<sizeof(descriptor)>().copy_from(
      base::byte_span_from_ref(base::allow_nonunique_obj, descriptor));
  if (!payload.empty()) {
    buf_span.subspan(sizeof(descriptor))
        .copy_from(base::as_byte_span(payload));
  }
  return buffer;
}

TEST(MachineIdProviderWinTest, GetId) {
  EXPECT_TRUE(MachineIdProvider().HasId());

  const std::string id1 = MachineIdProvider().GetMachineId();
  EXPECT_NE(std::string(), id1);

  const std::string id2 = MachineIdProvider().GetMachineId();
  EXPECT_EQ(id1, id2);
}

TEST(MachineIdProviderWinTest, ParseSerialNumberValid) {
  constexpr std::string_view kPayload("ABC12345\0", 9);
  std::vector<uint8_t> buffer =
      BuildDescriptorBuffer(sizeof(STORAGE_DEVICE_DESCRIPTOR), kPayload);
  EXPECT_EQ("ABC12345",
            MachineIdProvider::ParseSerialNumberForTesting(buffer));
}

TEST(MachineIdProviderWinTest, ParseSerialNumberZeroOffset) {
  // SerialNumberOffset == 0 indicates no serial number is available. Even
  // though byte 0 of the descriptor holds Version (0x28 = '('), parsing must
  // return an empty string instead of reading the header.
  std::vector<uint8_t> buffer = BuildDescriptorBuffer(0, "");
  EXPECT_EQ("", MachineIdProvider::ParseSerialNumberForTesting(buffer));
}

TEST(MachineIdProviderWinTest, ParseSerialNumberOffsetInsideDescriptor) {
  std::vector<uint8_t> buffer = BuildDescriptorBuffer(
      offsetof(STORAGE_DEVICE_DESCRIPTOR, RawDeviceProperties) - 1,
      std::string_view("ABC\0", 4));
  EXPECT_EQ("", MachineIdProvider::ParseSerialNumberForTesting(buffer));
}

TEST(MachineIdProviderWinTest, ParseSerialNumberAtRawDevicePropertiesOffset) {
  constexpr DWORD kRawPropsOffset =
      offsetof(STORAGE_DEVICE_DESCRIPTOR, RawDeviceProperties);
  std::vector<uint8_t> buffer = BuildDescriptorBuffer(kRawPropsOffset, "");
  // Place a null-terminated serial number starting at RawDeviceProperties
  // (within the struct tail padding when RawPropertiesLength == 0).
  constexpr std::string_view kShortSerial("AB\0", 3);
  base::span<uint8_t>(buffer)
      .subspan(kRawPropsOffset, kShortSerial.size())
      .copy_from(base::as_byte_span(kShortSerial));
  EXPECT_EQ("AB", MachineIdProvider::ParseSerialNumberForTesting(buffer));
}

TEST(MachineIdProviderWinTest, ParseSerialNumberOffsetOutOfBounds) {
  constexpr std::string_view kPayload("ABC\0", 4);
  std::vector<uint8_t> buffer = BuildDescriptorBuffer(
      sizeof(STORAGE_DEVICE_DESCRIPTOR) + kPayload.size(), kPayload);
  EXPECT_EQ("", MachineIdProvider::ParseSerialNumberForTesting(buffer));
}

TEST(MachineIdProviderWinTest, ParseSerialNumberMissingNullTerminator) {
  std::vector<uint8_t> buffer =
      BuildDescriptorBuffer(sizeof(STORAGE_DEVICE_DESCRIPTOR), "UNTERMINATED");
  EXPECT_EQ("", MachineIdProvider::ParseSerialNumberForTesting(buffer));
}

TEST(MachineIdProviderWinTest, ParseSerialNumberTruncatedBuffer) {
  std::vector<uint8_t> buffer(sizeof(STORAGE_DEVICE_DESCRIPTOR) - 1, 0);
  EXPECT_EQ("", MachineIdProvider::ParseSerialNumberForTesting(buffer));
}

}  // namespace
}  // namespace metrics
