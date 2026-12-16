// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Playback and export of the exact audio sent to and received from the
// server.

import type {BigBuffer} from '//resources/mojo/mojo/public/mojom/base/big_buffer.mojom-webui.js';

import {BrowserProxy} from './browser_proxy.js';
import type {AudioSegment, AudioStream} from './ttc_debug.mojom-webui.js';
import {download} from './util.js';

// The most audio GetAudio() returns per call.
// LINT.IfChange(MaxRange)
const MAX_RANGE_MS = 15 * 60 * 1000;
// LINT.ThenChange(//chrome/browser/ttc/debug/ttc_session_audio_recorder.h:MaxRange)

interface Pcm {
  samples: Int16Array<ArrayBuffer>;
  sampleRate: number;
}

// Exposed for tests.
interface LastPlayback {
  stream: AudioStream;
  samples: number;
  sampleRate: number;
  first: number;
}

declare global {
  interface Window {
    ttcLastPlayback?: LastPlayback;
  }
}

let audioContext: AudioContext|null = null;
let currentSource: AudioBufferSourceNode|null = null;
// Incremented by each playRange() call, so that a slow, older request does
// not start after a newer one.
let playRequest = 0;

function bigBufferToBytes(bigBuffer: BigBuffer): Uint8Array<ArrayBuffer> {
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
    stream: AudioStream, range: AudioSegment): Promise<Pcm> {
  // The browser treats a negative or non-finite time as a bad message and
  // closes the pipe; never send one.
  const {startMs, endMs} = range;
  if (!Number.isFinite(startMs) || !Number.isFinite(endMs) || startMs < 0 ||
      endMs < 0) {
    return {samples: new Int16Array(0), sampleRate: 0};
  }
  const {pcm16, sampleRate} =
      await BrowserProxy.getInstance().handler.getAudio(stream, range);
  const bytes = bigBufferToBytes(pcm16);
  const samples = new Int16Array(
      bytes.buffer, bytes.byteOffset, Math.floor(bytes.byteLength / 2));
  return {samples, sampleRate};
}

async function play(request: number, stream: AudioStream, range: AudioSegment) {
  const {samples, sampleRate} = await fetchPcm(stream, range);
  if (request !== playRequest || !samples.length) {
    return;
  }
  // Set before touching audio output, so that tests don't need an audio
  // device.
  window.ttcLastPlayback = {
    stream,
    samples: samples.length,
    sampleRate,
    first: samples[0]!,
  };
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

// Plays `range` of `stream`, replacing any earlier playback.
export function playRange(stream: AudioStream, range: AudioSegment) {
  const request = ++playRequest;
  play(request, stream, range).catch((error: unknown) => {
    // Not a page error: e.g. the machine has no audio output.
    console.warn('Could not play audio', error);
  });
}

// A WAV file of the `length` samples in `chunks`.
function encodeWav(
    chunks: Array<Int16Array<ArrayBuffer>>, length: number,
    sampleRate: number): Blob {
  const header = new ArrayBuffer(44);
  const view = new DataView(header);
  const writeString = (offset: number, text: string) => {
    for (let i = 0; i < text.length; ++i) {
      view.setUint8(offset + i, text.charCodeAt(i));
    }
  };
  const dataBytes = length * 2;
  writeString(0, 'RIFF');
  view.setUint32(4, 36 + dataBytes, true);
  writeString(8, 'WAVE');
  writeString(12, 'fmt ');
  view.setUint32(16, 16, true);
  view.setUint16(20, 1, true);  // PCM
  view.setUint16(22, 1, true);  // Mono
  view.setUint32(24, sampleRate, true);
  view.setUint32(28, sampleRate * 2, true);
  view.setUint16(32, 2, true);
  view.setUint16(34, 16, true);
  writeString(36, 'data');
  view.setUint32(40, dataBytes, true);
  return new Blob([header, ...chunks], {type: 'audio/wav'});
}

// Downloads all of `stream` as a WAV file, with silence where nothing was
// recorded. The audio is fetched in chunks of at most MAX_RANGE_MS, the most
// GetAudio() returns per call.
export async function exportWav(stream: AudioStream, name: string) {
  const {segments} =
      await BrowserProxy.getInstance().handler.getAudioSegments(stream);
  const first = segments[0];
  const last = segments[segments.length - 1];
  if (!first || !last) {
    return;
  }
  const chunks: Array<Int16Array<ArrayBuffer>> = [];
  let sampleRate = 0;
  let length = 0;
  for (let start = first.startMs; start < last.endMs; start += MAX_RANGE_MS) {
    const end = Math.min(start + MAX_RANGE_MS, last.endMs);
    const pcm = await fetchPcm(stream, {startMs: start, endMs: end});
    sampleRate = pcm.sampleRate;
    // GetAudio() returns nothing, not silence, for a range without any audio.
    const samples = pcm.samples.length ?
        pcm.samples :
        new Int16Array(Math.round((end - start) * sampleRate / 1000));
    chunks.push(samples);
    length += samples.length;
  }
  if (!length) {
    return;
  }
  download(
      encodeWav(chunks, length, sampleRate), `ttc_${name}_${Date.now()}.wav`);
}
