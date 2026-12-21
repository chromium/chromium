// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

'use strict';

/**
 * @typedef {Object} DecodeAudioDataTestOptions
 * @property {string} description Human-readable test description.
 * @property {string} audioUrl Relative URL of the encoded audio asset.
 * @property {string=} mimeType MIME type + codec string passed to
 *     HTMLAudioElement.canPlayType() to skip cleanly on builds without
 *     proprietary codecs.
 * @property {number=} sampleRate OfflineAudioContext sample rate in Hz
 *     (defaults to 48000). Match the fixture's decoded rate to avoid mixing
 *     sinc resampling into decode latency.
 * @property {number=} concurrency Number of simultaneous decodeAudioData()
 *     calls per iteration (defaults to 1).
 * @property {number=} minDurationSec Minimum decoded AudioBuffer duration in
 *     seconds used to catch silent partial-decode truncation.
 * @property {number=} expectedChannels Expected decoded channel count.
 * @property {number=} warmUpCount Warm-up iterations discarded before
 *     measuring (defaults to 2).
 * @property {number=} iterationCount Measured iterations (defaults to 5).
 * @property {string=} tracingCategories Comma-separated trace categories.
 * @property {Array<string>=} traceEventsToMeasure Trace slices to aggregate.
 */

/**
 * Drives an end-to-end BaseAudioContext.decodeAudioData() blink_perf story.
 *
 * The encoded audio file is fetched once into memory before timing starts, and
 * fresh ArrayBuffer copies (required because decodeAudioData() detaches its
 * input buffer) are prepared outside the timed window so each sample measures
 * only demuxing, IPC, decoding, and AudioBuffer assembly.
 */
class DecodeAudioDataBenchmark {
  static #TIMEOUT_MS = 15000;

  /** @type {DecodeAudioDataTestOptions} */
  #options;
  #isDone = false;
  /** @type {Uint8Array|null} */
  #encodedBytes = null;
  /** @type {OfflineAudioContext|null} */
  #context = null;

  /** @param {DecodeAudioDataTestOptions} options */
  constructor(options) {
    this.#options = options;
  }

  /** Registers the benchmark with Blink's PerfTestRunner harness. */
  start() {
    if (this.#options.mimeType &&
        !document.createElement('audio').canPlayType(this.#options.mimeType)) {
      this.#skip(
          `Skipping test: unsupported MIME type ${this.#options.mimeType}`);
      return;
    }

    PerfTestRunner.startMeasureValuesAsync({
      unit: 'ms',
      description: this.#options.description,
      done: () => {
        this.#isDone = true;
      },
      run: () => this.#run(),
      warmUpCount: this.#options.warmUpCount ?? 2,
      iterationCount: this.#options.iterationCount ?? 5,
      tracingCategories: this.#options.tracingCategories,
      traceEventsToMeasure: this.#options.traceEventsToMeasure,
    });
  }

  /**
   * Skips the story cleanly under Telemetry when a codec is unavailable.
   *
   * @param {string} message
   */
  #skip(message) {
    PerfTestRunner.log('FATAL: ' + message);
    const finishSkip = () => {
      if (window.testRunner) {
        testRunner.notifyDone();
      }
    };
    if (window.testRunner && window.testRunner.telemetryIsRunning) {
      testRunner.waitForTelemetry([], finishSkip);
    } else {
      finishSkip();
    }
  }

  /**
   * Fetches the encoded audio fixture once into a reusable Uint8Array.
   *
   * @return {Promise<Uint8Array>}
   */
  async #loadEncodedBytes() {
    const response = await fetch(this.#options.audioUrl);
    if (!response.ok) {
      throw new Error(
          `Failed to fetch ${this.#options.audioUrl}: HTTP ${response.status}`);
    }
    const bytes = new Uint8Array(await response.arrayBuffer());
    if (bytes.byteLength === 0) {
      throw new Error(`Audio fixture ${this.#options.audioUrl} is empty`);
    }
    return bytes;
  }

  /**
   * Validates a decoded AudioBuffer against basic sanity and truncation bounds.
   *
   * @param {AudioBuffer} audioBuffer
   */
  #validateDecodedBuffer(audioBuffer) {
    if (!audioBuffer || audioBuffer.length <= 0 ||
        audioBuffer.numberOfChannels <= 0 || audioBuffer.sampleRate <= 0) {
      throw new Error('decodeAudioData() returned an invalid AudioBuffer');
    }
    if (this.#options.expectedChannels !== undefined &&
        audioBuffer.numberOfChannels !== this.#options.expectedChannels) {
      throw new Error(
          `Expected ${this.#options.expectedChannels} channels, got ${
              audioBuffer.numberOfChannels}`);
    }
    if (this.#options.minDurationSec !== undefined &&
        audioBuffer.duration < this.#options.minDurationSec) {
      throw new Error(
          `Decoded duration ${audioBuffer.duration.toFixed(3)}s is below ` +
          `expected minimum ${this.#options.minDurationSec}s`);
    }
  }

  /**
   * Runs a single timed iteration of `concurrency` decodeAudioData() calls.
   *
   * @return {Promise<void>}
   */
  async #runIteration() {
    PerfTestRunner.gc();

    const concurrency = this.#options.concurrency ?? 1;
    // decodeAudioData() detaches each input ArrayBuffer, so prepare fresh
    // copies outside the timed window.
    const inputBuffers = Array.from(
        {length: concurrency}, () => this.#encodedBytes.slice().buffer);

    PerfTestRunner.addRunTestStartMarker();
    const startTime = performance.now();

    const decodePromise = Promise.all(
        inputBuffers.map((buf) => this.#context.decodeAudioData(buf)));
    // Prevent an unhandled rejection if timeoutPromise wins the race and
    // in-flight decodeAudioData() promises later reject on page teardown.
    decodePromise.catch(() => {});

    let timer = null;
    const timeoutPromise = new Promise((_, reject) => {
      timer = setTimeout(() => {
        timer = null;
        reject(new Error('decodeAudioData() timed out'));
      }, DecodeAudioDataBenchmark.#TIMEOUT_MS);
    });

    let decodedBuffers;
    let elapsedMs;
    try {
      decodedBuffers = await Promise.race([decodePromise, timeoutPromise]);
      elapsedMs = performance.now() - startTime;
    } finally {
      if (timer !== null) {
        clearTimeout(timer);
      }
      // Always close the trace marker before measureValueAsync advances
      // completedIterations, and exclude AudioBuffer validation from the
      // traced window.
      PerfTestRunner.addRunTestEndMarker();
    }

    for (const audioBuffer of decodedBuffers) {
      this.#validateDecodedBuffer(audioBuffer);
    }

    PerfTestRunner.measureValueAsync(elapsedMs);
  }

  async #run() {
    try {
      this.#encodedBytes = await this.#loadEncodedBytes();
      const sampleRate = this.#options.sampleRate ?? 48000;
      this.#context = new OfflineAudioContext(1, 1, sampleRate);

      while (!this.#isDone) {
        await this.#runIteration();
      }
    } catch (error) {
      if (this.#isDone) {
        return;
      }
      this.#isDone = true;
      PerfTestRunner.logFatalError(PerfTestRunner.formatException(
          'running decodeAudioData perf test', error));
    }
  }
}

/**
 * Starts a BaseAudioContext.decodeAudioData() blink_perf benchmark.
 *
 * @param {DecodeAudioDataTestOptions} options
 */
function runDecodeAudioDataPerfTest(options) {
  new DecodeAudioDataBenchmark(options).start();
}
