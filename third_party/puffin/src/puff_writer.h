// Copyright 2017 The Chromium OS Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef SRC_PUFF_WRITER_H_
#define SRC_PUFF_WRITER_H_

#include <cstddef>
#include <cstdint>
#include <optional>

#include "puffin/src/include/puffin/common.h"
#include "puffin/src/puff_data.h"

namespace puffin {

// An abstract class for writing data into a puffed buffer. Data can be
// literals, lengths, distances, or metadata. Extensions of this class can
// define how the puffed data should reside in the puffed buffer.
class PuffWriterInterface {
 public:
  virtual ~PuffWriterInterface() = default;

  // Inserts data. This function does not need to check for the validity of data
  // . e.g. length > 285, etc.
  //
  // |pd|          IN   The data to put into the puffed buffer. |pd.type|
  //                    defines the type of the data.
  // Returns false if it fails.
  virtual bool Insert(const PuffData& pd) = 0;

  // Fluesh any buffer or internal state to the output.
  // Returns false if it fails.
  virtual bool Flush() = 0;

  // Returns the number of bytes processed and written into the puff buffer.
  virtual size_t Size() = 0;
};

class BufferPuffWriter : public PuffWriterInterface {
 public:
  // Constructs a writer into caller-owned `puff_buf` (which must outlive this
  // object), capped at `puff_size` bytes or `std::min(puff_size, *max_size)` if
  // `max_size` is set. If `puff_buf` is null, counts bytes without writing,
  // ignoring `puff_size` and capping at `*max_size` (or `SIZE_MAX` if unset).
  BufferPuffWriter(uint8_t* puff_buf,
                   size_t puff_size,
                   std::optional<size_t> max_size = std::nullopt);

  ~BufferPuffWriter() override = default;

  // Returns false, leaving writer state unchanged, if `pd` is invalid,
  // exceeds the size cap, makes the pending literal run longer than 65663
  // bytes, or fails `read_fn`. After a failure, callers can still insert
  // smaller items or call `Flush()` and `Size()`.
  bool Insert(const PuffData& pd) override;
  bool Flush() override;
  size_t Size() override;

 private:
  // Flushes the literals into the output and resets the state.
  bool FlushLiterals();

  // Returns true if `needed` more bytes fit within `max_size_`.
  bool HasSpace(size_t needed) const;

  // The pointer to the puffed stream. This should not be deallocated.
  uint8_t* puff_buf_out_;

  // Maximum output size in bytes.
  size_t max_size_;

  // The offset to the next data in the buffer.
  size_t index_{0};

  // Marks where the length of data should be written after the |index_| has
  // moved forward.
  size_t len_index_{0};

  // The number of literals currently been written (or cached).
  size_t cur_literals_length_{0};

  // States when writing into the puffed buffer.
  enum class State {
    kWritingNonLiteral = 0,
    kWritingSmallLiteral,
    kWritingLargeLiteral,
  } state_{State::kWritingNonLiteral};

  DISALLOW_COPY_AND_ASSIGN(BufferPuffWriter);
};

}  // namespace puffin

#endif  // SRC_PUFF_WRITER_H_
