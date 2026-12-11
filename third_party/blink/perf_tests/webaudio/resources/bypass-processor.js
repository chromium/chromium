// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

'use strict';

/**
 * Pass-through AudioWorkletProcessor used by audio-worklet-node.html.
 */
class BypassProcessor extends AudioWorkletProcessor {
  /**
   * Copies all input channels directly to the output buffer.
   *
   * @param {Array<Array<Float32Array>>} inputs
   * @param {Array<Array<Float32Array>>} outputs
   * @return {boolean}
   */
  process(inputs, outputs) {
    const input = inputs[0];
    const output = outputs[0];
    for (let channel = 0; channel < input.length; ++channel) {
      output[channel].set(input[channel]);
    }
    return true;
  }
}

registerProcessor('bypass-processor', BypassProcessor);
