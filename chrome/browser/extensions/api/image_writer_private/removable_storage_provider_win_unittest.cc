// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/extensions/api/image_writer_private/removable_storage_provider.h"

#include <windows.h>

#include <stddef.h>
#include <stdint.h>
#include <winioctl.h>

#include <string>
#include <vector>

#include "base/containers/span.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace extensions {
namespace {

constexpr size_t kHeaderSize = sizeof(STORAGE_DEVICE_DESCRIPTOR);
constexpr uint32_t kFirstStringOffset =
    offsetof(STORAGE_DEVICE_DESCRIPTOR, RawDeviceProperties);

// Returns a descriptor-sized buffer with `contents` placed at `offset`.
std::vector<uint8_t> MakeDescriptor(uint32_t offset,
                                    std::string_view contents,
                                    size_t total_size = 128) {
  std::vector<uint8_t> buffer(total_size, 0u);
  for (size_t i = 0; i < contents.size() && offset + i < buffer.size(); ++i) {
    buffer[offset + i] = static_cast<uint8_t>(contents[i]);
  }
  return buffer;
}

std::string Parse(base::span<const uint8_t> buffer, uint32_t offset) {
  return RemovableStorageProvider::ParseDescriptorStringForTesting(buffer,
                                                                   offset);
}

TEST(RemovableStorageProviderWinTest, ReadsWellFormedString) {
  const std::vector<uint8_t> buffer =
      MakeDescriptor(kFirstStringOffset, "SanDisk");
  EXPECT_EQ("SanDisk", Parse(buffer, kFirstStringOffset));
}

TEST(RemovableStorageProviderWinTest, ZeroOffsetMeansNoString) {
  const std::vector<uint8_t> buffer =
      MakeDescriptor(kFirstStringOffset, "SanDisk");
  EXPECT_EQ("", Parse(buffer, 0));
}

TEST(RemovableStorageProviderWinTest, OffsetIntoFixedHeaderIsRejected) {
  std::vector<uint8_t> buffer = MakeDescriptor(kFirstStringOffset, "SanDisk");
  // A driver may not point the string at its own header fields.
  buffer[4] = 'X';
  buffer[5] = 0;
  EXPECT_EQ("", Parse(buffer, 4));
}

TEST(RemovableStorageProviderWinTest, OffsetPastTheResponseIsRejected) {
  const std::vector<uint8_t> buffer =
      MakeDescriptor(kFirstStringOffset, "SanDisk");
  EXPECT_EQ("", Parse(buffer, static_cast<uint32_t>(buffer.size())));
  EXPECT_EQ("", Parse(buffer, static_cast<uint32_t>(buffer.size() + 1)));
  EXPECT_EQ("", Parse(buffer, 0xFFFFFFFFu));
}

// A device that fills the whole response with non-zero bytes leaves no
// terminator for the string to end at. Reading it must not run past the
// response.
TEST(RemovableStorageProviderWinTest, UnterminatedStringIsRejected) {
  std::vector<uint8_t> buffer(128, 0xAAu);
  EXPECT_EQ("", Parse(buffer, kFirstStringOffset));
  EXPECT_EQ("", Parse(buffer, static_cast<uint32_t>(buffer.size() - 1)));
}

// The last byte of the response may legitimately be the terminator.
TEST(RemovableStorageProviderWinTest, TerminatorAtEndOfResponseIsAccepted) {
  std::vector<uint8_t> buffer(128, 0xAAu);
  buffer.back() = 0u;
  const std::string parsed = Parse(buffer, static_cast<uint32_t>(kHeaderSize));
  EXPECT_EQ(buffer.size() - 1 - kHeaderSize, parsed.size());
}

TEST(RemovableStorageProviderWinTest, EmptyStringAtValidOffset) {
  const std::vector<uint8_t> buffer = MakeDescriptor(kFirstStringOffset, "");
  EXPECT_EQ("", Parse(buffer, kFirstStringOffset));
}

}  // namespace
}  // namespace extensions
