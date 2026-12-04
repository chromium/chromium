// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/metrics/bucket_ranges.h"

#include <utility>

#include "base/check_op.h"
#include "base/containers/span.h"
#include "base/metrics/crc32.h"

namespace base {

BucketRanges::BucketRanges(size_t num_ranges)
    : ranges_(num_ranges, 0), checksum_(0) {}

BucketRanges::BucketRanges(Ranges ranges, uint32_t checksum)
    : ranges_(std::move(ranges)), checksum_(checksum) {
  DCHECK_EQ(checksum_, CalculateChecksum());
}

BucketRanges::~BucketRanges() = default;

// static
uint32_t BucketRanges::CalculateChecksum(
    base::span<const HistogramBase::Sample32> ranges) {
  // Crc of empty ranges happens to be 0. This early exit avoids computing a
  // checksum on an empty span.
  if (ranges.empty()) {
    return 0;
  }

  // Checksum is seeded with the ranges "size".
  return Crc32(static_cast<uint32_t>(ranges.size()),
               base::as_byte_span(ranges));
}

uint32_t BucketRanges::CalculateChecksum() const {
  return CalculateChecksum(ranges_);
}

bool BucketRanges::HasValidChecksum() const {
  return CalculateChecksum() == checksum_;
}

void BucketRanges::ResetChecksum() {
  checksum_ = CalculateChecksum();
}

bool BucketRanges::Equals(const BucketRanges* other) const {
  return checksum_ == other->checksum_ && ranges_ == other->ranges_;
}

}  // namespace base
