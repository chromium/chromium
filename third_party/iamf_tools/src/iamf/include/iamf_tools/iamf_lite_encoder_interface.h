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
#ifndef INCLUDE_IAMF_TOOLS_IAMF_LITE_ENCODER_INTERFACE_H_
#define INCLUDE_IAMF_TOOLS_IAMF_LITE_ENCODER_INTERFACE_H_

#include <cstdint>
#include <span>
#include <vector>

#include "iamf_tools_api_types.h"

namespace iamf_tools {
namespace api {

/*!\brief Encodes a single-element IAMF bitstream from planar audio.
 *
 * Proto-free streaming encoder interface (e.g., created via
 * `IamfLiteEncoderFactory`). For multi-element streams or parameter block
 * metadata, see `IamfEncoderInterface`.
 *
 *  // Get a lite encoder (e.g., stereo Opus).
 *  std::unique_ptr<IamfLiteEncoderInterface> encoder = ...;
 *
 *  // Reusable buffer, later redundant copies won't change size.
 *  std::vector<uint8_t> descriptor_obus;
 *  bool kNoRedundantCopy = false;
 *  bool output_obus_are_finalized = false;
 *  IamfStatus status = encoder->GetDescriptorObus(
 *      kNoRedundantCopy, descriptor_obus, output_obus_are_finalized);
 *  if (!status.ok()) {
 *    // Handle error.
 *  }
 *  // Broadcast the "initial" descriptor OBUs to allow consumers to sync.
 *
 *  // Reusable planar input buffers in canonical channel order (ACN for
 *  // Ambisonics; ITU/IAMF standard order for loudspeaker layouts).
 *  const uint32_t num_samples_per_frame = encoder->GetNumSamplesPerFrame();
 *  std::vector<double> left_channel(num_samples_per_frame);
 *  std::vector<double> right_channel(num_samples_per_frame);
 *  std::array<std::span<const double>, 2> channel_samples = {
 *      left_channel, right_channel};
 *
 *  // Reusable output buffer; grows toward the maximum size of a temporal unit.
 *  std::vector<uint8_t> temporal_unit_obus;
 *
 *  // Repeat descriptors every so often to help clients sync. In practice,
 *  // an API user would determine something based on their use case. For
 *  // example to aim for ~5 seconds of output audio between descriptors.
 *  const int kDescriptorRepeatInterval = 100;
 *  while (encoder->GeneratingTemporalUnits()) {
 *    if (iteration_count % kDescriptorRepeatInterval == 0) {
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
 *    // Fill `left_channel` and `right_channel` with samples in [-1.0, 1.0].
 *    IamfStatus status = encoder->EncodePlanar(channel_samples);
 *    if (!status.ok()) {
 *      // Handle error.
 *    }
 *
 *    if (done_receiving_all_audio) {
 *      status = encoder->FinalizeEncode();
 *      if (!status.ok()) {
 *        // Handle error.
 *      }
 *    }
 *
 *    // Flush OBUs for the next temporal unit.
 *    status = encoder->OutputTemporalUnit(temporal_unit_obus);
 *    if (!status.ok()) {
 *      // Handle error.
 *    }
 *    // Broadcast the temporal unit OBUs.
 *  }
 *  // Data generation is done. Fetch finalized descriptors (with accurate
 *  // loudness) if any consumers require them.
 *  status = encoder->GetDescriptorObus(
 *      kNoRedundantCopy, descriptor_obus, output_obus_are_finalized);
 *  if (!status.ok()) {
 *    // Handle error.
 *  }
 */
class IamfLiteEncoderInterface {
 public:
  virtual ~IamfLiteEncoderInterface() = default;

  /*!\brief Gets the latest descriptor OBUs.
   *
   * When `GeneratingTemporalUnits` returns true, these represent preliminary
   * descriptor OBUs. After `GeneratingTemporalUnits` returns false, these
   * represent the finalized OBUs.
   *
   * When streaming IAMF, it is important to regularly provide
   * "redundant copies" which help downstream clients sync. The exact
   * cadence is not mandated and depends on use case.
   *
   * Mix Presentation OBUs contain loudness information, which is only
   * possible to know after all data OBUs are generated. Other OBUs with
   * metadata may also be updated (e.g. fields representing the number of
   * samples). Typically, after encoding is finished, a final call to get
   * non-redundant OBUs with accurate loudness information is encouraged.
   * Auxiliary fields in other descriptor OBUs may also change.
   *
   * \param redundant_copy True to request a "redundant" copy.
   * \param descriptor_obus Finalized OBUs.
   * \param output_obus_are_finalized `true` when the output OBUs are
   *        finalized. `false` otherwise.
   * \return `IamfStatus::OkStatus()` if successful. A specific status on
   *         failure.
   */
  virtual IamfStatus GetDescriptorObus(
      bool redundant_copy, std::vector<uint8_t>& descriptor_obus,
      bool& output_obus_are_finalized) const = 0;

  /*!\brief Gets the encoder delay in samples.
   *
   * Certain settings or codecs have an inherent delay in the encoding process.
   * E.g. pre-skip in Opus. Typically the output Audio Frame OBUs will signal
   * this delay by signalling `samples_to_trim_at_start`. This delay may be
   * useful to help synchronize the input audio with the output temporal units.
   *
   * \return Encoder delay in samples.
   */
  virtual uint32_t GetEncoderDelay() const = 0;

  /*!\brief Gets the number of samples per frame required by the encoder.
   *
   * \return Number of samples per frame per channel.
   */
  virtual uint32_t GetNumSamplesPerFrame() const = 0;

  /*!\brief Returns whether this encoder is generating temporal units.
   *
   * \return True until the last temporal unit is output, then false.
   */
  virtual bool GeneratingTemporalUnits() const = 0;

  /*!\brief Adds planar audio data for one temporal unit of a single-element
   *        encoder.
   *
   * Channels in `channel_samples` must be ordered according to the canonical
   * channel order of the configured `AudioElementType` (ACN order for
   * Ambisonics; ITU/IAMF standard channel order for loudspeaker layouts).
   *
   * \param channel_samples Planar audio samples `[channel][sample]`
   *        normalized to `[-1.0, 1.0]`.
   * \return `IamfStatus::OkStatus()` if successful. A specific status on
   *         failure (e.g. if the encoder has multiple audio elements or the
   *         number of channels does not match the audio element).
   */
  virtual IamfStatus EncodePlanar(
      std::span<const std::span<const double>> channel_samples) = 0;

  /*!\brief Outputs data OBUs corresponding to one temporal unit.
   *
   * \param temporal_unit_obus Output OBUs corresponding to this temporal unit.
   * \return `IamfStatus::OkStatus()` if successful. A specific status on
   *         failure.
   */
  virtual IamfStatus OutputTemporalUnit(
      std::vector<uint8_t>& temporal_unit_obus) = 0;

  /*!\brief Finalizes the process of adding samples.
   *
   * This will signal the underlying codecs to flush all remaining samples,
   * as well as trim samples from the end.
   *
   * After this is called, the encoder should be flushed (with
   * `OutputTemporalUnit`) until `GeneratingTemporalUnits` returns false.
   *
   * \return `IamfStatus::OkStatus()` if successful. A specific status on
   *         failure.
   */
  virtual IamfStatus FinalizeEncode() = 0;
};

}  // namespace api
}  // namespace iamf_tools

#endif  // INCLUDE_IAMF_TOOLS_IAMF_LITE_ENCODER_INTERFACE_H_
