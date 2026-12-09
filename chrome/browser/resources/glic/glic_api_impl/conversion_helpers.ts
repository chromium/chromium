// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Primitive and shared helper functions for converting between mojom types and
// client API types. Kept separate from conversions.ts so generated
// struct_conversions.ts can import these without circular dependencies.
//
// Summary of conventions:
// * Window and tab IDs are sent using int32 in mojo, but made opaque strings
//   for the public API.
// * Optional types in Mojo use null, but optional types in the public API use
//   undefined.

import type {BigBuffer} from '//resources/mojo/mojo/public/mojom/base/big_buffer.mojom-webui.js';
import type {ByteString} from '//resources/mojo/mojo/public/mojom/base/byte_string.mojom-webui.js';
import type {ProtoWrapper} from '//resources/mojo/mojo/public/mojom/base/proto_wrapper.mojom-webui.js';
import type {Time, TimeDelta} from '//resources/mojo/mojo/public/mojom/base/time.mojom-webui.js';
import type {BitmapN32} from '//resources/mojo/skia/public/mojom/bitmap.mojom-webui.js';
import {AlphaType} from '//resources/mojo/skia/public/mojom/image_info.mojom-webui.js';
import type {Origin} from '//resources/mojo/url/mojom/origin.mojom-webui.js';
import type {Url} from '//resources/mojo/url/mojom/url.mojom-webui.js';

import {Platform} from '../glic_api/glic_api.js';

import type {RgbaImage} from './image_utils.js';
import {ImageAlphaType, ImageColorType} from './image_utils.js';

export const conversionSettings = {
  platform: undefined as Platform | undefined,
  omitFaviconInTabData: false as boolean,
};

function streamFromBuffer(buffer: Uint8Array): ReadableStream<Uint8Array> {
  return new ReadableStream<Uint8Array>({
    start(controller) {
      controller.enqueue(buffer);
      controller.close();
    },
  });
}

export function idToClient(windowId: number): string;
export function idToClient(windowId: number|null): string|undefined;
export function idToClient(windowId: number|null): string|undefined {
  if (windowId === null) {
    return undefined;
  }

  if (Number.isNaN(windowId)) {
    return '0';
  }

  return `${windowId}`;
}

export function idFromClient(windowId: string): number;
export function idFromClient(windowId: string|undefined): number|null;
export function idFromClient(windowId: string|undefined): number|null {
  if (windowId === undefined) {
    return null;
  }

  const parsed = parseInt(windowId);
  if (Number.isNaN(parsed)) {
    return 0;
  }

  return parsed;
}

export function optionalToClient<T>(value: T|null) {
  return value ?? undefined;
}

export function optionalFromClient<T>(value: T|undefined) {
  return value ?? null;
}

export function numberToClient(value: bigint|number): number;
export function numberToClient(value: bigint|number|null): number|undefined;
export function numberToClient(value: bigint|number|null): number|undefined {
  return value === null ? undefined : Number(value);
}

export function bigIntFromClient(value: number): bigint;
export function bigIntFromClient(value: number|undefined): bigint|null;
export function bigIntFromClient(value: number|undefined): bigint|null {
  return value === undefined ? null : BigInt(value);
}

export function urlToClient(url: Url): string;
export function urlToClient(url: Url|null): string|undefined;
export function urlToClient(url: Url|null): string|undefined {
  return url ?? undefined;
}

export function urlFromClient(url: string): Url;
export function urlFromClient(url: string|undefined): Url|null;
export function urlFromClient(url: string|undefined): Url|null {
  return url ?? null;
}

export function originToClient(origin: Origin): string;
export function originToClient(origin: Origin|null): string|undefined;
export function originToClient(origin: Origin|null): string|undefined {
  if (!origin) {
    return undefined;
  }
  if (!origin.scheme) {
    return '';
  }
  const originBase = `${origin.scheme}://${origin.host}`;
  if (origin.port) {
    return `${originBase}:${origin.port}`;
  }
  return originBase;
}

export function originToClientOpaqueAsNull(origin: Origin): string;
export function originToClientOpaqueAsNull(origin: Origin|null): string|
    undefined;
export function originToClientOpaqueAsNull(origin: Origin|null): string|
    undefined {
  if (origin?.nonceIfOpaque) {
    return 'null';
  }
  return originToClient(origin);
}

export function byteArrayToClient(bytes: number[]): ArrayBuffer;
export function byteArrayToClient(bytes: number[]|null): ArrayBuffer|undefined;
export function byteArrayToClient(bytes: number[]|null): ArrayBuffer|undefined {
  return bytes ? new Uint8Array(bytes).buffer : undefined;
}

export function byteArrayFromClient(buffer: ArrayBuffer): number[];
export function byteArrayFromClient(buffer: ArrayBuffer|undefined): number[]|
    null;
export function byteArrayFromClient(buffer: ArrayBuffer|undefined): number[]|
    null {
  return buffer ? Array.from(new Uint8Array(buffer)) : null;
}

export function byteStreamToClient(bytes: number[]): ReadableStream<Uint8Array>;
export function byteStreamToClient(bytes: number[]|null):
    ReadableStream<Uint8Array>|undefined;
export function byteStreamToClient(bytes: number[]|null):
    ReadableStream<Uint8Array>|undefined {
  return bytes ? streamFromBuffer(new Uint8Array(bytes)) : undefined;
}

export function byteStringToClient(value: ByteString): string;
export function byteStringToClient(value: ByteString|null): string|undefined;
export function byteStringToClient(value: ByteString|null): string|undefined {
  return value ? new TextDecoder().decode(new Uint8Array(value.data)) :
                 undefined;
}

export function byteStringFromClient(value: string): ByteString;
export function byteStringFromClient(value: string|undefined): ByteString|null;
export function byteStringFromClient(value: string|undefined): ByteString|null {
  return value !== undefined ?
      {data: Array.from(new TextEncoder().encode(value))} :
      null;
}

export function protoWrapperToClient(protoWrapper: ProtoWrapper|null|undefined):
    ReadableStream<Uint8Array>|undefined {
  if (!protoWrapper) {
    return undefined;
  }
  const buffer = getArrayBufferFromBigBuffer(protoWrapper.smuggled);
  return buffer && streamFromBuffer(new Uint8Array(buffer));
}

// Microseconds between Windows epoch (1601-01-01 00:00:00 UTC) used by
// base::Time / mojo_base.mojom.Time and Unix epoch (1970-01-01 00:00:00 UTC)
// used by JS Date.
// See also:
// - chrome/browser/resources/new_tab_page/modules/calendar/common.ts
// - chrome/browser/resources/context_hub/memory_banks/memory_banks.ts
// - ui/webui/resources/cr_components/history_clusters/clusters.ts
export const WINDOWS_TO_UNIX_EPOCH_OFFSET_US: bigint = 11644473600000000n;

export function timeToClient(time: Time|null|undefined): Date|undefined {
  if (!time || time.internalValue === 0n) {
    return undefined;
  }
  const unixEpochMs =
      Number((time.internalValue - WINDOWS_TO_UNIX_EPOCH_OFFSET_US) / 1000n);
  return new Date(unixEpochMs);
}

/** Takes a time value in milliseconds and converts to a Mojo TimeDelta. */
export function timeDeltaFromClient(durationMs: number = 0): TimeDelta {
  if (!Number.isFinite(durationMs)) {
    throw new Error('Invalid duration value: ' + durationMs);
  }
  return {microseconds: BigInt(Math.floor(durationMs * 1000))};
}

export function getArrayBufferFromBigBuffer(bigBuffer: BigBuffer): ArrayBuffer|
    undefined {
  if (bigBuffer.bytes !== undefined) {
    return new Uint8Array(bigBuffer.bytes).buffer;
  }
  return bigBuffer.sharedMemory?.bufferHandle
      .mapBuffer(0, bigBuffer.sharedMemory.size)
      .buffer;
}

export function bitmapN32ToRGBAImage(bitmap: BitmapN32): RgbaImage|undefined {
  if (bitmap.imageInfo.width === 0 || bitmap.imageInfo.height === 0) {
    return undefined;
  }
  const bytes = getArrayBufferFromBigBuffer(bitmap.pixelData);
  if (!bytes || bytes.byteLength === 0) {
    return undefined;
  }
  // Color type on Android is different from other platforms. Because color type
  // isn't transmitted over mojo, we need use platform to detect it here.
  const colorType = conversionSettings.platform === Platform.ANDROID ?
      ImageColorType.RGBA :
      ImageColorType.BGRA;

  return {
    width: bitmap.imageInfo.width,
    height: bitmap.imageInfo.height,
    dataRGBA: bytes,
    alphaType: bitmap.imageInfo.alphaType === AlphaType.PREMUL ?
        ImageAlphaType.PREMUL :
        ImageAlphaType.UNPREMUL,
    colorType,
  };
}
