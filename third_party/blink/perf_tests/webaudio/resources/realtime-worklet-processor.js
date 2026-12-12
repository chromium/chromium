// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

'use strict';

/**
 * Real-time AudioWorkletProcessor used by realtime-audio-worklet.html.
 *
 * Outputs a near-silent constant DC offset (-120 dBFS) on every channel so
 * Chromium's silence detector stays inactive and AudioWorklet JS runs on every
 * render quantum with minimal DSP variance.
 *
 * MessagePort protocol:
 * - In:  `{type: 'ping', id}` -> Out: `{type: 'pong', id, quanta}`
 * - In:  `{type: 'window', windowQuanta}` -> Out: `{type: 'window-done',
 *        quanta}` once `windowQuanta` additional quanta have been rendered.
 */
class RealtimeWorkletProcessor extends AudioWorkletProcessor {
  // Near-silent DC offset (-120 dBFS) keeps the audio graph non-silent without
  // producing audible output on developer machines or test hardware.
  static #DC_OFFSET = 1e-6;

  #quanta = 0;
  #targetQuanta = -1;

  constructor() {
    super();
    this.port.onmessage = (event) => this.#handleMessage(event);
  }

  /** @param {MessageEvent} event */
  #handleMessage(event) {
    const msg = event.data;
    if (!msg) {
      return;
    }
    if (msg.type === 'ping') {
      this.port.postMessage({type: 'pong', id: msg.id, quanta: this.#quanta});
    } else if (msg.type === 'window') {
      if (msg.windowQuanta <= 0) {
        this.port.postMessage({type: 'window-done', quanta: this.#quanta});
      } else {
        this.#targetQuanta = this.#quanta + msg.windowQuanta;
      }
    }
  }

  /**
   * Renders one 128-frame quantum and checks for window completion.
   *
   * @param {Array<Array<Float32Array>>} inputs
   * @param {Array<Array<Float32Array>>} outputs
   * @return {boolean}
   */
  process(inputs, outputs) {
    ++this.#quanta;
    const output = outputs[0];
    if (output) {
      for (const channel of output) {
        channel.fill(RealtimeWorkletProcessor.#DC_OFFSET);
      }
    }

    if (this.#targetQuanta > 0 && this.#quanta >= this.#targetQuanta) {
      this.#targetQuanta = -1;
      this.port.postMessage({type: 'window-done', quanta: this.#quanta});
    }
    return true;
  }
}

registerProcessor('realtime-worklet-processor', RealtimeWorkletProcessor);
