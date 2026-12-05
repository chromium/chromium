// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// A set of utility functions to perform WSOLA.

#ifndef MEDIA_FILTERS_WSOLA_INTERNALS_H_
#define MEDIA_FILTERS_WSOLA_INTERNALS_H_

#include <utility>

#include "base/containers/span.h"
#include "media/base/media_export.h"

namespace media {

class AudioBus;

namespace internal {

using Interval = std::pair<size_t, size_t>;

// Dot-product of channels of two AudioBus. For each AudioBus an offset is
// given. `dot_product[k]` is the dot-product of channel `k`. The caller should
// allocate sufficient space for `dot_product`.
MEDIA_EXPORT void MultiChannelDotProduct(const AudioBus* a,
                                         size_t frame_offset_a,
                                         const AudioBus* b,
                                         size_t frame_offset_b,
                                         size_t num_frames,
                                         base::span<float> dot_product);

// Energies of sliding windows of channels are interleaved.
// The number windows is `input->frames()` - (`frames_per_window` - 1), hence,
// the method assumes `energy` must be, at least, of size
// (`input->frames()` - (`frames_per_window` - 1)) * `input->channels()`.
MEDIA_EXPORT void MultiChannelMovingBlockEnergies(const AudioBus* input,
                                                  size_t frames_per_window,
                                                  base::span<float> energy);

// Fit the curve f(x) = a * x^2 + b * x + c such that
//   f(-1) = y[0]
//   f(0) = y[1]
//   f(1) = y[2]
// and return the maximum, assuming that y[0] <= y[1] >= y[2].
MEDIA_EXPORT void QuadraticInterpolation(base::span<const float, 3> y_values,
                                         float* extremum,
                                         float* extremum_value);

// Search a subset of all candid blocks. The search is performed every
// `decimation` frames. This reduces complexity by a factor of about
// 1 / `decimation`. A cubic interpolation is used to have a better estimate of
// the best match.
MEDIA_EXPORT size_t
DecimatedSearch(size_t decimation,
                Interval exclude_interval,
                const AudioBus* target_block,
                const AudioBus* search_segment,
                base::span<const float> energy_target_block,
                base::span<const float> energy_candid_blocks);

// Search [`low_limit`, `high_limit`] of `search_segment` to find a block that
// is most similar to `target_block`. `energy_target_block` is the energy of the
// `target_block`. `energy_candidate_blocks` is the energy of all blocks within
// `search_block`.
MEDIA_EXPORT size_t FullSearch(size_t low_limit,
                               size_t hight_limimit,
                               Interval exclude_interval,
                               const AudioBus* target_block,
                               const AudioBus* search_block,
                               base::span<const float> energy_target_block,
                               base::span<const float> energy_candidate_blocks);

// Find the index of the block, within `search_block`, that is most similar
// to `target_block`. Obviously, the returned index is w.r.t. `search_block`.
// `exclude_interval` is an interval that is excluded from the search.
// `energy_scratch` must have at least
// `search_block->channels() * (search_block->frames() - target_block->frames()
// + 1)` elements so that repeated calls do not allocate.
MEDIA_EXPORT size_t OptimalIndex(const AudioBus* search_block,
                                 const AudioBus* target_block,
                                 Interval exclude_interval,
                                 base::span<float> energy_scratch);

// Return a "periodic" Hann window. This is the first L samples of an L+1
// Hann window. It is perfect reconstruction for overlap-and-add.
MEDIA_EXPORT void GetPeriodicHanningWindow(base::span<float> window);

}  // namespace internal

}  // namespace media

#endif  // MEDIA_FILTERS_WSOLA_INTERNALS_H_
