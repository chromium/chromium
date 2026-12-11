// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

'use strict';

/** @const {string} */
const DEFAULT_WEBAUDIO_TRACE_CATEGORY =
    'disabled-by-default-webaudio.audionode';

/**
 * @typedef {Object} WebAudioTracingOptions
 * @property {string=} targetCategory Comma-separated trace categories.
 * @property {Array<string>} targetEvents Trace slice names to aggregate.
 */

/**
 * @typedef {Object} WebAudioPerfTestOptions
 * @property {string} description Human-readable test description.
 * @property {function(): (OfflineAudioContext|Promise<OfflineAudioContext>)}
 *   graphBuilder Builds and returns the OfflineAudioContext to render.
 * @property {WebAudioTracingOptions} tracingOptions Tracing configuration.
 * @property {number=} warmUpCount Warm-up iterations discarded before
 * measuring.
 * @property {number=} iterationCount Measured iterations.
 */

/**
 * @typedef {Object} SeriesNodePerfTestOptions
 * @property {string} description Human-readable test description.
 * @property {function(new:AudioNode, BaseAudioContext, Object=)}
 *   nodeConstructor AudioNode subclass constructor.
 * @property {number} nodeCount Number of nodes connected in series.
 * @property {Object=} nodeOptions Options passed to each node constructor.
 * @property {number=} sampleRate OfflineAudioContext sample rate in Hz.
 * @property {number=} length OfflineAudioContext length in sample frames.
 * @property {Array<string>} targetEvents Trace slice names to aggregate.
 */

/**
 * @typedef {Object} ParallelNodePerfTestOptions
 * @property {string} description Human-readable test description.
 * @property {function(new:AudioNode, BaseAudioContext, Object=)}
 *   nodeConstructor AudioNode subclass constructor.
 * @property {number} nodeCount Number of nodes connected in parallel.
 * @property {Object=} nodeOptions Options passed to each node constructor.
 * @property {number=} sourceOffset ConstantSourceNode offset value.
 * @property {number=} sampleRate OfflineAudioContext sample rate in Hz.
 * @property {number=} length OfflineAudioContext length in sample frames.
 * @property {Array<string>} targetEvents Trace slice names to aggregate.
 */

/**
 * @typedef {Object} WaveShaperPerfTestOptions
 * @property {string} description Human-readable test description.
 * @property {OverSampleType} oversample WaveShaperNode oversampling mode.
 * @property {number=} renderQuantumSize Optional explicit render quantum size.
 * @property {number=} curveSize Number of samples in the shaping curve.
 * @property {number=} sampleRate OfflineAudioContext sample rate in Hz.
 * @property {number=} renderDuration Render duration in seconds.
 * @property {Array<string>} targetEvents Trace slice names to aggregate.
 */

/**
 * Set up and perform an OfflineAudioContext perf test with the given options.
 *
 * @param {WebAudioPerfTestOptions} testOptions
 */
function runWebAudioPerfTest(testOptions) {
  let isDone = false;

  async function runIterations() {
    try {
      while (!isDone) {
        const context = await testOptions.graphBuilder();
        PerfTestRunner.addRunTestStartMarker();
        const startTime = PerfTestRunner.now();
        await context.startRendering();
        PerfTestRunner.measureValueAsync(PerfTestRunner.now() - startTime);
        PerfTestRunner.addRunTestEndMarker();
      }
    } catch (error) {
      isDone = true;
      PerfTestRunner.logException('running WebAudio perf test', error);
    }
  }

  PerfTestRunner.startMeasureValuesAsync({
    unit: 'ms',
    description: testOptions.description,
    done: () => {
      isDone = true;
    },
    run: runIterations,
    warmUpCount: testOptions.warmUpCount ?? 2,
    iterationCount: testOptions.iterationCount ?? 5,
    tracingCategories: testOptions.tracingOptions.targetCategory ??
        DEFAULT_WEBAUDIO_TRACE_CATEGORY,
    traceEventsToMeasure: testOptions.tracingOptions.targetEvents,
  });
}

/**
 * Creates multiple AudioNodes that are serially connected.
 *
 * @template T
 * @param {BaseAudioContext} context
 * @param {function(new:T, BaseAudioContext, Object=)} NodeConstructor
 * @param {number} numberOfNodes
 * @param {Object=} nodeOptions
 * @return {{head: T, tail: T, nodes: Array<T>}}
 */
function createAndConnectNodesInSeries(
    context, NodeConstructor, numberOfNodes, nodeOptions = {}) {
  /** @type {Array<T>} */
  const testNodes = [];
  for (let i = 0; i < numberOfNodes; ++i) {
    testNodes.push(new NodeConstructor(context, nodeOptions));
    if (i > 0) {
      testNodes[i - 1].connect(testNodes[i]);
    }
  }
  return {
    head: testNodes[0],
    tail: testNodes[numberOfNodes - 1],
    nodes: testNodes,
  };
}

/**
 * Creates multiple AudioNodes.
 *
 * @template T
 * @param {BaseAudioContext} context
 * @param {function(new:T, BaseAudioContext, Object=)} NodeConstructor
 * @param {number} numberOfNodes
 * @param {Object=} nodeOptions
 * @return {Array<T>}
 */
function createNodes(
    context, NodeConstructor, numberOfNodes, nodeOptions = {}) {
  /** @type {Array<T>} */
  const testNodes = [];
  for (let i = 0; i < numberOfNodes; ++i) {
    testNodes.push(new NodeConstructor(context, nodeOptions));
  }
  return testNodes;
}

/**
 * Creates a mono AudioBuffer with up-ramp samples.
 *
 * @param {number} length Number of sample frames.
 * @param {number} sampleRate Sample rate in Hz.
 * @return {AudioBuffer}
 */
function createMonoRampBuffer(length, sampleRate) {
  const buffer = new AudioBuffer({numberOfChannels: 1, length, sampleRate});
  const channelData = buffer.getChannelData(0);
  for (let i = 0; i < length; ++i) {
    channelData[i] = i / length;
  }
  return buffer;
}

/**
 * Creates a pre-calculated Float32Array soft-clipping curve for WaveShaper perf
 * tests.
 *
 * @param {number} size Curve length.
 * @return {Float32Array}
 */
function createWaveShaperTestCurve(size) {
  const curve = new Float32Array(size);
  for (let i = 0; i < size; ++i) {
    const x = (i * 2) / size - 1;
    curve[i] = Math.tanh(x);
  }
  return curve;
}

/**
 * Creates a pre-calculated Float32Array static sine audio signal for WaveShaper
 * perf tests.
 *
 * @param {number} length Sample frame length.
 * @param {number} sampleRate Sample rate in Hz.
 * @return {Float32Array}
 */
function createWaveShaperTestAudioData(length, sampleRate) {
  const data = new Float32Array(length);
  for (let i = 0; i < length; ++i) {
    data[i] = Math.sin((2 * Math.PI * 440 * i) / sampleRate);
  }
  return data;
}

/**
 * Runs a perf test with a ConstantSourceNode feeding a serial chain of nodes.
 *
 * @param {SeriesNodePerfTestOptions} options
 */
function runSeriesNodePerfTest(options) {
  const sampleRate = options.sampleRate ?? 48000;
  const length = options.length ?? 48000;

  runWebAudioPerfTest({
    description: options.description,
    graphBuilder: () => {
      const context = new OfflineAudioContext(1, length, sampleRate);
      const source = new ConstantSourceNode(context);
      const chain = createAndConnectNodesInSeries(
          context, options.nodeConstructor, options.nodeCount,
          options.nodeOptions);
      source.connect(chain.head);
      chain.tail.connect(context.destination);
      source.start();
      return context;
    },
    tracingOptions: {
      targetEvents: options.targetEvents,
    },
  });
}

/**
 * Runs a perf test with a ConstantSourceNode fanning out to parallel nodes.
 *
 * @param {ParallelNodePerfTestOptions} options
 */
function runParallelNodePerfTest(options) {
  const sampleRate = options.sampleRate ?? 48000;
  const length = options.length ?? 48000;
  const sourceOffset = options.sourceOffset ?? 1;

  runWebAudioPerfTest({
    description: options.description,
    graphBuilder: () => {
      const context = new OfflineAudioContext(1, length, sampleRate);
      const source = new ConstantSourceNode(context, {offset: sourceOffset});
      const testNodes = createNodes(
          context, options.nodeConstructor, options.nodeCount,
          options.nodeOptions);
      for (const node of testNodes) {
        source.connect(node);
        node.connect(context.destination);
      }
      source.start();
      return context;
    },
    tracingOptions: {
      targetEvents: options.targetEvents,
    },
  });
}

/**
 * Runs a stereo WaveShaperNode perf test with a pre-computed shaping curve and
 * sine input buffer.
 *
 * @param {WaveShaperPerfTestOptions} options
 */
function runWaveShaperPerfTest(options) {
  const sampleRate = options.sampleRate ?? 48000;
  const renderDuration = options.renderDuration ?? 2.0;
  const totalFrames = sampleRate * renderDuration;
  const curveSize = options.curveSize ?? 1024;

  const curve = createWaveShaperTestCurve(curveSize);
  const staticAudioData =
      createWaveShaperTestAudioData(totalFrames, sampleRate);

  PerfTestRunner.gc();

  runWebAudioPerfTest({
    description: options.description,
    graphBuilder: () => {
      /** @type {OfflineAudioContextOptions} */
      const contextOptions = {
        numberOfChannels: 2,
        length: totalFrames,
        sampleRate,
      };
      if (options.renderQuantumSize !== undefined) {
        contextOptions.renderQuantumSize = options.renderQuantumSize;
      }
      const context = new OfflineAudioContext(contextOptions);

      const buffer = context.createBuffer(2, totalFrames, sampleRate);
      for (let channel = 0; channel < 2; ++channel) {
        buffer.getChannelData(channel).set(staticAudioData);
      }

      const source = new AudioBufferSourceNode(context, {buffer});
      const waveShaper = new WaveShaperNode(context, {
        curve,
        oversample: options.oversample,
      });

      source.connect(waveShaper);
      waveShaper.connect(context.destination);
      source.start(0);
      return context;
    },
    tracingOptions: {
      targetEvents: options.targetEvents,
    },
  });
}
