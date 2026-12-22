/*
 * Copyright (c) 2025, Alliance for Open Media. All rights reserved
 *
 * This source code is subject to the terms of the BSD 3-Clause Clear License
 * and the Alliance for Open Media Patent License 1.0. If the BSD 3-Clause Clear
 * License was not distributed with this source code in the LICENSE file, you
 * can obtain it at www.aomedia.org/license/software-license/bsd-3-c-c. If the
 * Alliance for Open Media Patent License 1.0 was not distributed with this
 * source code in the PATENTS file, you can obtain it at
 * www.aomedia.org/license/patent.
 */
#ifndef INCLUDE_IAMF_TOOLS_IAMF_ENCODER_INTERFACE_H_
#define INCLUDE_IAMF_TOOLS_IAMF_ENCODER_INTERFACE_H_

#include "iamf_lite_encoder_interface.h"
#include "iamf_tools_api_types.h"
#include "iamf_tools_encoder_api_types.h"

namespace iamf_tools {
namespace api {

/*!\brief Encodes an IAMF bitstream with full multi-element and parameter block
 *        support.
 *
 * Extends `IamfLiteEncoderInterface` with `Encode(const IamfTemporalUnitData&)`
 * for streams configured via protocol buffers (e.g., created via
 * `IamfEncoderFactory`). Single-element encoders can also use the inherited
 * `EncodePlanar()` method.
 *
 *  // Get an encoder.
 *  std::unique_ptr<IamfEncoderInterface> encoder = ...;
 *
 *  // Reusable buffer; later redundant copies won't change size.
 *  std::vector<uint8_t> descriptor_obus;
 *  // Control flow is adjusted when the output is being "streamed" to a
 *  // consumer, such as via a livestream to many users. Certain implementations
 *  // may automatically pack the OBUs correctly (such as to a file), without
 *  // following the extra streaming control flow.
 *  if (streaming) {
 *    bool kNoRedundantCopy = false;
 *    bool output_obus_are_finalized = false;
 *    IamfStatus status = encoder->GetDescriptorObus(
 *        kNoRedundantCopy, descriptor_obus, output_obus_are_finalized);
 *    if (!status.ok()) {
 *      // Handle error.
 *    }
 *    // Broadcast the "initial" descriptor OBUs to allow consumers to sync.
 *  }
 *  // If not streaming, it is safe to skip the call. Safe to use anyway.
 *
 *  // Reusable input buffer. Hardcode an LFE and stereo audio element to show
 *  // multi-dimensionality. Hardcode 1024 samples per frame. The same
 *  // backing allocation can be used for each frame.
 *  using ChannelLabel::Label;
 *  const std::span<const double> kEmptyFrame;
 *  IamfTemporalUnitData temporal_unit_data = {
 *      .parameter_block_id_to_metadata = {},
 *      .audio_element_id_to_data =
 *          {
 *              {0, {{LFE, kEmptyFrame}}},
 *              {1, {{L2, kEmptyFrame}, {R2, kEmptyFrame}}},
 *          },
 *  };
 *  // Reusable buffer. It will grow towards the maximum size of an output
 *  // temporal unit.
 *  std::vector<uint8_t> temporal_unit_obus;
 *
 *  // Repeat descriptors every so often to help clients sync. In practice,
 *  // an API user would determine something based on their use case. For
 *  // example, aim for ~5 seconds of output audio between descriptors.
 *  const int kDescriptorRepeatInterval = 100;
 *  while (encoder->GeneratingTemporalUnits()) {
 *    if (streaming && iteration_count % kDescriptorRepeatInterval == 0) {
 *      bool kRedundantCopy = true;
 *      bool output_obus_are_finalized = false;
 *      // Broadcast the redundant descriptor OBUs.
 *      IamfStatus status = encoder->GetDescriptorObus(
 *          kRedundantCopy, descriptor_obus, output_obus_are_finalized);
 *      if (!status.ok()) {
 *        // Handle error.
 *      }
 *    }
 *
 *    // Fill `temporal_unit_data` for this frame.
 *    for (each audio element) {
 *      for (each channel label from the current element) {
 *        // Fill the slot in `temporal_unit_data` for this audio element and
 *        // channel label.
 *      }
 *    }
 *    // Fill any parameter blocks.
 *    for (each parameter block metadata) {
 *      // Fill the slot in `temporal_unit_data` for this parameter block.
 *    }
 *
 *    IamfStatus status = encoder->Encode(temporal_unit_data);
 *    if (!status.ok()) {
 *      // Handle error.
 *    }
 *
 *    if (done_receiving_all_audio) {
 *      encoder->FinalizeEncode();
 *    }
 *
 *    // Flush OBUs for the next temporal unit.
 *    encoder->OutputTemporalUnit(temporal_unit_obus);
 *    if (streaming) {
 *      // Broadcast the temporal unit OBUs.
 *    }
 *    // Otherwise, they are automatically flushed to the file.
 *  }
 *  // Data generation is done. Perform some cleanup.
 *  if (streaming) {
 *    bool kNoRedundantCopy = false;
 *    bool output_obus_are_finalized = false;
 *    IamfStatus status = encoder->GetDescriptorObus(
 *        kNoRedundantCopy, descriptor_obus, output_obus_are_finalized);
 *    if (!status.ok()) {
 *      // Handle error.
 *    }
 *    // If any consumers require accurate descriptors (loudness), notify them.
 *  }
 *  // Otherwise, they were already flushed to file.
 */
class IamfEncoderInterface : public IamfLiteEncoderInterface {
 public:
  /*!\brief Adds audio data and parameter block metadata for one temporal unit.
   *
   * Typically, an entire frame of audio should be added at once, along with any
   * associated parameter block metadata. The number of audio samples is
   * configured based on the `CodecConfigObu` metadata at encoder creation.
   *
   * For single-element encoders without parameter blocks, `EncodePlanar()`
   * (inherited from `IamfLiteEncoderInterface`) can be used instead.
   *
   * \param temporal_unit_data Temporal unit to add.
   * \return `IamfStatus::OkStatus()` if successful. A specific status on
   *         failure.
   */
  virtual IamfStatus Encode(const IamfTemporalUnitData& temporal_unit_data) = 0;
};

}  // namespace api
}  // namespace iamf_tools

#endif  // INCLUDE_IAMF_TOOLS_IAMF_ENCODER_INTERFACE_H_
