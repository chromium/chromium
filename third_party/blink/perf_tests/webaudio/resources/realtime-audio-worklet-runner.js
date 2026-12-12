// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

'use strict';

/**
 * @typedef {Object} RealtimeAudioWorkletTestOptions
 * @property {string} description Human-readable test description.
 * @property {string} processorUrl Relative URL of the AudioWorklet module.
 * @property {string} processorName Registered AudioWorkletProcessor name.
 * @property {number=} warmUpCount Warm-up windows discarded before measuring.
 * @property {number=} iterationCount Measured audio-quantum windows.
 * @property {string=} tracingCategories Comma-separated trace categories.
 * @property {Array<string>=} traceEventsToMeasure Trace slices to aggregate.
 */

/**
 * Drives a real-time interactive AudioContext + AudioWorklet blink_perf story.
 *
 * Each iteration spans roughly one second of rendered audio quanta, bounded by
 * the processor's own quantum counter so the amount of audio work stays fixed
 * across scheduling jitter. During each window, the main thread periodically
 * pings the processor over MessagePort to sample round-trip latency while
 * Telemetry records CPU durations for the requested audio/webaudio trace
 * events.
 */
class RealtimeAudioWorkletBenchmark {
  static #RENDER_QUANTUM_FRAMES = 128;
  static #TIMEOUT_MS = 15000;
  static #PING_INTERVAL_MS = 20;

  /** @type {RealtimeAudioWorkletTestOptions} */
  #options;
  #isDone = false;
  #failed = false;
  /** @type {AudioContext|null} */
  #context = null;
  /** @type {AudioWorkletNode|null} */
  #workletNode = null;
  #nextPingId = 1;
  /** @type {Map<number, {resolve: function(number): void, timer: number}>} */
  #pendingPongs = new Map();
  /** @type {?{resolve: function(): void, timer: number}} */
  #pendingWindow = null;

  /** @param {RealtimeAudioWorkletTestOptions} options */
  constructor(options) {
    this.#options = options;
  }

  /** Registers the benchmark with Blink's PerfTestRunner harness. */
  start() {
    PerfTestRunner.startMeasureValuesAsync({
      unit: 'ms',
      description: this.#options.description,
      done: () => this.#teardown(),
      run: () => this.#run(),
      warmUpCount: this.#options.warmUpCount ?? 2,
      iterationCount: this.#options.iterationCount ?? 5,
      tracingCategories: this.#options.tracingCategories,
      traceEventsToMeasure: this.#options.traceEventsToMeasure,
    });
  }

  /** Clears all pending MessagePort ping timers. */
  #clearPendingPongs() {
    for (const {timer} of this.#pendingPongs.values()) {
      clearTimeout(timer);
    }
    this.#pendingPongs.clear();
  }

  /** Stops the benchmark, clears pending timers, and closes AudioContext. */
  #teardown() {
    this.#isDone = true;
    this.#clearPendingPongs();
    if (this.#pendingWindow) {
      clearTimeout(this.#pendingWindow.timer);
      this.#pendingWindow = null;
    }
    if (this.#workletNode) {
      this.#workletNode.port.onmessage = null;
      this.#workletNode.onprocessorerror = null;
      this.#workletNode = null;
    }
    if (this.#context) {
      const context = this.#context;
      this.#context = null;
      context.close().catch(() => {});
    }
  }

  /** @param {string} message */
  #fail(message) {
    if (this.#failed || this.#isDone) {
      return;
    }
    this.#failed = true;
    this.#teardown();
    PerfTestRunner.logFatalError(message);
  }

  /**
   * Races a promise against `#TIMEOUT_MS` and always clears the timer.
   *
   * @template T
   * @param {Promise<T>} promise
   * @param {string|function(): string} errorMessage
   * @return {Promise<T>}
   */
  async #withTimeout(promise, errorMessage) {
    // Prevent unhandled rejections if `promise` rejects after timing out.
    promise.catch(() => {});
    let timer = 0;
    try {
      return await Promise.race([
        promise,
        new Promise((_, reject) => {
          timer = setTimeout(() => {
            const message = typeof errorMessage === 'function' ?
                errorMessage() :
                errorMessage;
            reject(new Error(message));
          }, RealtimeAudioWorkletBenchmark.#TIMEOUT_MS);
        }),
      ]);
    } finally {
      clearTimeout(timer);
    }
  }

  /** @param {MessageEvent} event */
  #onProcessorMessage(event) {
    const msg = event.data;
    if (!msg) {
      return;
    }
    if (msg.type === 'pong') {
      const pending = this.#pendingPongs.get(msg.id);
      if (pending) {
        clearTimeout(pending.timer);
        this.#pendingPongs.delete(msg.id);
        pending.resolve(msg.quanta);
      }
    } else if (msg.type === 'window-done' && this.#pendingWindow) {
      const pending = this.#pendingWindow;
      this.#pendingWindow = null;
      clearTimeout(pending.timer);
      pending.resolve();
    }
  }

  /**
   * Sends a MessagePort ping to the worklet and resolves with round-trip time.
   *
   * @param {number} timeoutMs
   * @return {Promise<{rttMs: number, quanta: number}>}
   */
  #sendPing(timeoutMs) {
    return new Promise((resolve, reject) => {
      const id = this.#nextPingId++;
      const sentAt = performance.now();
      const timer = setTimeout(() => {
        this.#pendingPongs.delete(id);
        reject(new Error('AudioWorklet ping timed out'));
      }, timeoutMs);
      this.#pendingPongs.set(id, {
        timer,
        resolve: (quanta) => {
          resolve({rttMs: performance.now() - sentAt, quanta});
        },
      });
      this.#workletNode.port.postMessage({type: 'ping', id});
    });
  }

  /**
   * Waits until the processor has rendered at least one audio quantum so
   * warm-up and measured windows run against an active audio stream.
   *
   * @return {Promise<void>}
   */
  async #waitForRenderStart() {
    const deadline =
        performance.now() + RealtimeAudioWorkletBenchmark.#TIMEOUT_MS;
    while (!this.#isDone && !this.#failed) {
      const remainingMs = deadline - performance.now();
      if (remainingMs <= 0) {
        throw new Error('Timed out waiting for real-time audio rendering');
      }
      const {quanta} = await this.#sendPing(remainingMs);
      if (quanta > 0) {
        return;
      }
      await new Promise((resolve) => setTimeout(resolve, 10));
    }
  }

  /**
   * Asks the worklet to signal after rendering windowQuanta additional quanta.
   *
   * @param {number} windowQuanta
   * @return {Promise<void>}
   */
  #waitForWindowDone(windowQuanta) {
    return new Promise((resolve, reject) => {
      const timer = setTimeout(() => {
        this.#pendingWindow = null;
        reject(new Error('Timed out waiting for audio window'));
      }, RealtimeAudioWorkletBenchmark.#TIMEOUT_MS);
      this.#pendingWindow = {timer, resolve};
      this.#workletNode.port.postMessage({type: 'window', windowQuanta});
    });
  }

  /**
   * Runs one ~1-second quantum window while sampling MessagePort RTT.
   *
   * @param {number} windowQuanta
   * @return {Promise<void>}
   */
  async #runWindow(windowQuanta) {
    PerfTestRunner.addRunTestStartMarker();
    let windowDone = false;
    const windowPromise = this.#waitForWindowDone(windowQuanta).then(() => {
      windowDone = true;
    });
    const windowDoneNull = windowPromise.then(() => null);

    const roundTripTimesMs = [];
    try {
      while (!windowDone && !this.#isDone && !this.#failed) {
        const pingResult = await Promise.race([
          this.#sendPing(RealtimeAudioWorkletBenchmark.#TIMEOUT_MS),
          windowDoneNull,
        ]);
        if (pingResult) {
          roundTripTimesMs.push(pingResult.rttMs);
        }
        if (!windowDone && !this.#isDone && !this.#failed) {
          let sleepTimer = 0;
          try {
            await Promise.race([
              new Promise((resolve) => {
                sleepTimer = setTimeout(
                    resolve, RealtimeAudioWorkletBenchmark.#PING_INTERVAL_MS);
              }),
              windowPromise,
            ]);
          } finally {
            clearTimeout(sleepTimer);
          }
        }
      }
      await windowPromise;
    } finally {
      this.#clearPendingPongs();
    }
    if (this.#failed || this.#isDone) {
      return;
    }

    if (roundTripTimesMs.length === 0) {
      throw new Error('Expected at least one MessagePort RTT sample');
    }
    const meanRttMs = roundTripTimesMs.reduce((sum, value) => sum + value, 0) /
        roundTripTimesMs.length;

    // End the trace marker before measureValueAsync advances
    // completedIterations, so warmup labels match and the final
    // blink_perf.runTest slice closes before finish() stops tracing.
    PerfTestRunner.addRunTestEndMarker();
    PerfTestRunner.measureValueAsync(meanRttMs);
  }

  async #run() {
    try {
      this.#context = new AudioContext({latencyHint: 'interactive'});
      await this.#withTimeout(
          this.#context.audioWorklet.addModule(this.#options.processorUrl),
          'Timed out loading AudioWorklet module');
      this.#workletNode =
          new AudioWorkletNode(this.#context, this.#options.processorName, {
            numberOfInputs: 0,
            numberOfOutputs: 1,
            outputChannelCount: [2],
          });
      this.#workletNode.port.onmessage = (event) =>
          this.#onProcessorMessage(event);
      this.#workletNode.onprocessorerror = (event) => {
        this.#fail(
            `AudioWorkletProcessor error: ${event.message || 'unknown'}`);
      };
      this.#workletNode.connect(this.#context.destination);
      await this.#withTimeout(
          this.#context.resume(),
          () => `Timed out resuming AudioContext (state: ${
              this.#context?.state})`);

      await this.#waitForRenderStart();
      const windowQuanta = Math.max(
          1,
          Math.round(
              this.#context.sampleRate /
              RealtimeAudioWorkletBenchmark.#RENDER_QUANTUM_FRAMES));

      while (!this.#isDone && !this.#failed) {
        await this.#runWindow(windowQuanta);
      }
    } catch (error) {
      this.#fail(PerfTestRunner.formatException(
          'running realtime AudioWorklet perf test', error));
    }
  }
}

/**
 * Starts a real-time interactive AudioWorklet blink_perf benchmark.
 *
 * @param {RealtimeAudioWorkletTestOptions} options
 */
function runRealtimeAudioWorkletPerfTest(options) {
  new RealtimeAudioWorkletBenchmark(options).start();
}
