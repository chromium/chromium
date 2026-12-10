// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Playback of the exact audio sent to and received from the server.

import type {BigBuffer} from '//resources/mojo/mojo/public/mojom/base/big_buffer.mojom-webui.js';

import {BrowserProxy} from './browser_proxy.js';
import type {AudioStream} from './ttc_debug.mojom-webui.js';

interface Pcm {
  samples: Int16Array;
  sampleRate: number;
}

let audioContext: AudioContext|null = null;
let currentSource: AudioBufferSourceNode|null = null;
// Incremented by each playRange() call, so that a slow, older request does
// not start after a newer one.
let playRequest = 0;

function bigBufferToBytes(bigBuffer: BigBuffer): Uint8Array {
  if (bigBuffer.bytes !== undefined) {
    return new Uint8Array(bigBuffer.bytes);
  }
  if (bigBuffer.sharedMemory !== undefined) {
    const {bufferHandle, size} = bigBuffer.sharedMemory;
    try {
      const mapped = bufferHandle.mapBuffer(0, size);
      if (mapped.result !== Mojo.RESULT_OK) {
        throw new Error('Could not map audio buffer');
      }
      return new Uint8Array(mapped.buffer.slice(0));
    } finally {
      bufferHandle.close();
    }
  }
  console.warn('The browser could not allocate the audio buffer');
  return new Uint8Array(0);
}

async function fetchPcm(
    stream: AudioStream, startMs: number, endMs: number): Promise<Pcm> {
  // The browser treats a negative or non-finite time as a bad message and
  // closes the pipe; never send one.
  if (!Number.isFinite(startMs) || !Number.isFinite(endMs) || startMs < 0 ||
      endMs < 0) {
    return {samples: new Int16Array(0), sampleRate: 0};
  }
  const {pcm16, sampleRate} =
      await BrowserProxy.getInstance().handler.getAudio(stream, startMs, endMs);
  const bytes = bigBufferToBytes(pcm16);
  const samples = new Int16Array(
      bytes.buffer, bytes.byteOffset, Math.floor(bytes.byteLength / 2));
  return {samples, sampleRate};
}

async function play(
    request: number, stream: AudioStream, startMs: number, endMs: number) {
  const {samples, sampleRate} = await fetchPcm(stream, startMs, endMs);
  if (request !== playRequest || !samples.length) {
    return;
  }
  audioContext = audioContext || new AudioContext();
  await audioContext.resume();
  if (request !== playRequest) {
    return;
  }
  if (currentSource) {
    currentSource.stop();
  }
  const buffer = audioContext.createBuffer(1, samples.length, sampleRate);
  const channel = buffer.getChannelData(0);
  for (let i = 0; i < samples.length; ++i) {
    channel[i] = samples[i]! / 32768;
  }
  currentSource = audioContext.createBufferSource();
  currentSource.buffer = buffer;
  currentSource.connect(audioContext.destination);
  currentSource.start();
}

// Plays `stream` over [startMs, endMs), replacing any earlier playback.
export function playRange(stream: AudioStream, startMs: number, endMs: number) {
  const request = ++playRequest;
  play(request, stream, startMs, endMs).catch((error: unknown) => {
    // Not a page error: e.g. the machine has no audio output.
    console.warn('Could not play audio', error);
  });
}
