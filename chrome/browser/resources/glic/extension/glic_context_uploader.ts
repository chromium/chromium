// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

const INLINE_UPLOAD_MAX_BYTES = 1_048_576;          // 1 MiB
const MAX_PROCESS_FILE_RESPONSE_BYTES = 1_048_576;  // 1 MiB
const CACHE_TTL_MS = 5 * 60 * 1000;                 // 5 minutes
const DEFAULT_UPLOAD_FETCH_TIMEOUT_MS = 10_000;
const DEFAULT_CREATE_CONTEXT_DEADLINE_MS = 15_000;
const SESSION_KEY_PREFIX = 'glic_tab_ctx:';
const APC_ATTACHMENT_NAME = 'annotated_page_content.dat';
const APC_MIME_TYPE = 'application/x-protobuf; ' +
    'type=chrome_intelligence_proto_features.AnnotatedPageContent';
const TINK_AES_GCM_TYPE_URL =
    'type.googleapis.com/google.crypto.tink.AesGcmKey';

// assistant.lamda enum values:
const FILE_TYPE_ANNOTATED_PAGE_CONTENT = 18;
const FILE_SOURCE_BROWSER_CONTEXT = 7;
const PROCESSING_STATUS_UNSPECIFIED = 0;
const PROCESSING_STATUS_SUCCESS = 1;
const PROCESSING_STATUS_IN_PROGRESS = 2;

// google.rpc.Code values:
const RPC_STATUS_UNAUTHENTICATED = 16;

// Scotty Multiverse Push headers for bard-storage uploads.
const SCOTTY_PUSH_ID = 'feeds/mcudyrk2a4khkz';
const SCOTTY_TENANT_ID = 'bard-storage';

export interface SharedTabAttachmentContent {
  name: 'annotated_page_content.dat';
  referenceId?: string;
  encryptionMetadata: {
    isEncrypted: true,
    serializedKeyset: string,
  };
  blob: {
    blobId?: string,
          fileType: 'FILE_TYPE_ANNOTATED_PAGE_CONTENT',
          mimeType: typeof APC_MIME_TYPE,
          fileSource: 'FILE_SOURCE_BROWSER_CONTEXT',
    cacheKey?: string,
  };
}

export interface SharedTabEntry {
  tabId: string;
  title?: string;
  content?: SharedTabAttachmentContent;
}

export interface UploadedBrowserContext {
  modelQualityClientId?: string;
  sharedTabs: SharedTabEntry[];
}

export interface PreuploadBrowserContextResponse {
  status: 'uploaded'|'cached'|'empty';
}

export interface CreateBrowserContextResponse {
  browserContext?: UploadedBrowserContext;
}

interface CachedTabUploadEntry {
  sha256Hex: string;
  referenceId?: string;
  cacheKey?: string;
  blobId?: string;
  serializedKeyset: string;
  uploadedAtMs: number;
}

type SingleTabUploadResult =
    |{kind: 'uploaded' | 'cached', entry: CachedTabUploadEntry}|{kind: 'empty'}|
    {kind: 'invalidated'};

let uploadFetchTimeoutMs = DEFAULT_UPLOAD_FETCH_TIMEOUT_MS;
let createContextDeadlineMs = DEFAULT_CREATE_CONTEXT_DEADLINE_MS;
let nextStateVersion = 1;

const inFlightUploads = new Map<string, Promise<CachedTabUploadEntry|null>>();
const activeTabAbortControllers = new Map<string, Set<AbortController>>();
const documentEpochs = new Map<string, number>();
const tabGenerations = new Map<string, number>();
const documentStorageChains = new Map<string, Promise<void>>();
const utf8Encoder = new TextEncoder();
const utf8Decoder = new TextDecoder();

export function setUploadTimeoutsForTesting(timeouts: {
  fetchTimeoutMs?: number,
  createContextDeadlineMs?: number,
}): void {
  uploadFetchTimeoutMs =
      timeouts.fetchTimeoutMs ?? DEFAULT_UPLOAD_FETCH_TIMEOUT_MS;
  createContextDeadlineMs =
      timeouts.createContextDeadlineMs ?? DEFAULT_CREATE_CONTEXT_DEADLINE_MS;
}

// Expose test timeout hook on the extension service worker global scope since
// dynamic `import()` is disallowed inside `ServiceWorkerGlobalScope`.
(globalThis as Record<string, unknown>)['__setGlicUploadTimeoutsForTesting'] =
    setUploadTimeoutsForTesting;

function getTabKey(documentId: string, tabId: string): string {
  return `${documentId}:${tabId}`;
}

function getOrInitDocumentEpoch(documentId: string): number {
  let epoch = documentEpochs.get(documentId);
  if (epoch === undefined) {
    epoch = nextStateVersion++;
    documentEpochs.set(documentId, epoch);
  }
  return epoch;
}

function getOrInitTabGeneration(documentId: string, tabId: string): number {
  const tabKey = getTabKey(documentId, tabId);
  let generation = tabGenerations.get(tabKey);
  if (generation === undefined) {
    generation = nextStateVersion++;
    tabGenerations.set(tabKey, generation);
  }
  return generation;
}

function isEpochCurrent(documentId: string, expectedEpoch: number): boolean {
  return documentEpochs.get(documentId) === expectedEpoch;
}

function isTabStateCurrent(
    documentId: string, tabId: string, expectedEpoch: number,
    expectedTabGeneration: number): boolean {
  return isEpochCurrent(documentId, expectedEpoch) &&
      tabGenerations.get(getTabKey(documentId, tabId)) ===
      expectedTabGeneration;
}

function trackTabAbortController(
    documentId: string, tabId: string, controller: AbortController): void {
  const tabKey = getTabKey(documentId, tabId);
  let controllers = activeTabAbortControllers.get(tabKey);
  if (!controllers) {
    controllers = new Set();
    activeTabAbortControllers.set(tabKey, controllers);
  }
  controllers.add(controller);
}

function untrackTabAbortController(
    documentId: string, tabId: string, controller: AbortController): void {
  const tabKey = getTabKey(documentId, tabId);
  const controllers = activeTabAbortControllers.get(tabKey);
  if (!controllers) {
    return;
  }
  controllers.delete(controller);
  if (controllers.size === 0) {
    activeTabAbortControllers.delete(tabKey);
  }
}

function abortActiveUploadsForTab(
    documentId: string, tabId: string, reason: string): void {
  const tabKey = getTabKey(documentId, tabId);
  const controllers = activeTabAbortControllers.get(tabKey);
  if (!controllers) {
    return;
  }
  activeTabAbortControllers.delete(tabKey);
  for (const controller of controllers) {
    controller.abort(new DOMException(reason, 'AbortError'));
  }
}

function abortActiveUploadsForDocument(
    documentId: string, reason: string): void {
  const prefix = `${documentId}:`;
  for (const [key, controllers] of Array.from(
           activeTabAbortControllers.entries())) {
    if (key.startsWith(prefix)) {
      activeTabAbortControllers.delete(key);
      for (const controller of controllers) {
        controller.abort(new DOMException(reason, 'AbortError'));
      }
    }
  }
}

function buildFetchSignal(outerSignal?: AbortSignal): AbortSignal {
  const timeoutSignal = AbortSignal.timeout(uploadFetchTimeoutMs);
  return outerSignal ? AbortSignal.any([outerSignal, timeoutSignal]) :
                       timeoutSignal;
}

function raceWithAbortSignal<T>(
    promise: Promise<T>, signal: AbortSignal, onAbort: () => T): Promise<T> {
  if (signal.aborted) {
    return Promise.resolve(onAbort());
  }
  return new Promise<T>((resolve, reject) => {
    const handleAbort = () => resolve(onAbort());
    signal.addEventListener('abort', handleAbort, {once: true});
    promise.then(
        val => {
          signal.removeEventListener('abort', handleAbort);
          resolve(val);
        },
        err => {
          signal.removeEventListener('abort', handleAbort);
          reject(err);
        });
  });
}

function enqueueDocumentStorageOp<T>(
    documentId: string, op: () => Promise<T>): Promise<T> {
  const prev = documentStorageChains.get(documentId) ?? Promise.resolve();
  const next = prev.then(op, op);
  const settled = next.then(() => undefined, () => undefined);
  documentStorageChains.set(documentId, settled);
  void settled.finally(() => {
    if (documentStorageChains.get(documentId) === settled) {
      documentStorageChains.delete(documentId);
    }
  });
  return next;
}

function isRecord(val: unknown): val is Record<string, unknown> {
  return typeof val === 'object' && val !== null && !Array.isArray(val);
}

export function bytesToBase64(bytes: Uint8Array): string {
  const chunkSize = 0x8000;
  const chunks: string[] = [];
  for (let i = 0; i < bytes.length; i += chunkSize) {
    chunks.push(String.fromCharCode(...bytes.subarray(i, i + chunkSize)));
  }
  return btoa(chunks.join(''));
}

export function arrayBufferToPngDataUrl(buf: ArrayBuffer): string {
  return `data:image/png;base64,${bytesToBase64(new Uint8Array(buf))}`;
}

function bytesToHex(bytes: Uint8Array): string {
  let out = '';
  for (let i = 0; i < bytes.length; i++) {
    out += bytes[i]!.toString(16).padStart(2, '0');
  }
  return out;
}

async function computeSha256Hex(bytes: Uint8Array): Promise<string> {
  const digest = await crypto.subtle.digest('SHA-256', bytes as BufferSource);
  return bytesToHex(new Uint8Array(digest));
}

function encodeVarint(value: number): Uint8Array {
  let v = value >>> 0;
  const out: number[] = [];
  while (v >= 0x80) {
    out.push((v & 0x7f) | 0x80);
    v >>>= 7;
  }
  out.push(v);
  return new Uint8Array(out);
}

function concatBytes(parts: Uint8Array[]): Uint8Array {
  let total = 0;
  for (const part of parts) {
    total += part.length;
  }
  const merged = new Uint8Array(total);
  let offset = 0;
  for (const part of parts) {
    merged.set(part, offset);
    offset += part.length;
  }
  return merged;
}

function encodeVarintField(fieldNumber: number, value: number): Uint8Array {
  const tag = encodeVarint((fieldNumber << 3) | 0);
  return concatBytes([tag, encodeVarint(value)]);
}

function encodeBytesField(
    fieldNumber: number, payload: Uint8Array): Uint8Array {
  const tag = encodeVarint((fieldNumber << 3) | 2);
  return concatBytes([tag, encodeVarint(payload.length), payload]);
}

function encodeStringField(fieldNumber: number, text: string): Uint8Array {
  return encodeBytesField(fieldNumber, utf8Encoder.encode(text));
}

function buildTinkAesGcmKeyset(rawKey: Uint8Array, keyId: number): Uint8Array {
  // google.crypto.tink.AesGcmKey: version = 1 (0), key_value = 3 (32B raw key).
  const aesGcmKey = encodeBytesField(3, rawKey);

  // google.crypto.tink.KeyData: type_url = 1, value = 2, key_material_type = 3
  // (1 = SYMMETRIC).
  const keyData = concatBytes([
    encodeStringField(1, TINK_AES_GCM_TYPE_URL),
    encodeBytesField(2, aesGcmKey),
    encodeVarintField(3, 1),
  ]);

  // google.crypto.tink.Keyset.Key:
  // key_data = 1, status = 2 (1 = ENABLED), key_id = 3, output_prefix_type = 4
  // (1 = TINK).
  const keyEntry = concatBytes([
    encodeBytesField(1, keyData),
    encodeVarintField(2, 1),
    encodeVarintField(3, keyId),
    encodeVarintField(4, 1),
  ]);

  // google.crypto.tink.Keyset: primary_key_id = 1, key = 2.
  return concatBytes([
    encodeVarintField(1, keyId),
    encodeBytesField(2, keyEntry),
  ]);
}

async function encryptApcWithTinkAesGcm(apcBytes: Uint8Array): Promise<{
  encryptedBytes: Uint8Array,
  serializedKeysetBytes: Uint8Array,
  serializedKeysetBase64: string,
}> {
  const rawKeyId = crypto.getRandomValues(new Uint32Array(1))[0]! >>> 0;
  const keyId = (rawKeyId === 0 ? 1 : rawKeyId) >>> 0;
  const rawKey = crypto.getRandomValues(new Uint8Array(32));
  const iv = crypto.getRandomValues(new Uint8Array(12));

  try {
    const cryptoKey = await crypto.subtle.importKey(
        'raw', rawKey as BufferSource, {name: 'AES-GCM'}, false, ['encrypt']);
    const ciphertextAndTag = new Uint8Array(await crypto.subtle.encrypt(
        {name: 'AES-GCM', iv: iv as BufferSource, tagLength: 128}, cryptoKey,
        apcBytes as BufferSource));

    const prefix = new Uint8Array(5);
    prefix[0] = 0x01;
    prefix[1] = (keyId >>> 24) & 0xff;
    prefix[2] = (keyId >>> 16) & 0xff;
    prefix[3] = (keyId >>> 8) & 0xff;
    prefix[4] = keyId & 0xff;

    const encryptedBytes = concatBytes([prefix, iv, ciphertextAndTag]);
    const serializedKeysetBytes = buildTinkAesGcmKeyset(rawKey, keyId);
    return {
      encryptedBytes,
      serializedKeysetBytes,
      serializedKeysetBase64: bytesToBase64(serializedKeysetBytes),
    };
  } finally {
    rawKey.fill(0);
  }
}

function buildWebProcessFileRequest(params: {
  encryptedBytes: Uint8Array,
  serializedKeysetBytes: Uint8Array,
  scottyBlobId?: string,
}): Uint8Array {
  // EncryptionMetadata: is_encrypted = 1 (true), serialized_keyset = 2.
  const encryptionMetadata = concatBytes([
    encodeVarintField(1, 1),
    encodeBytesField(2, params.serializedKeysetBytes),
  ]);

  const attachmentFields: Uint8Array[] = [];
  if (params.scottyBlobId) {
    // Blob: blob_id = 1, file_type = 2 (18), file_source = 3 (7), mime_type
    // = 4.
    const blobProto = concatBytes([
      encodeStringField(1, params.scottyBlobId),
      encodeVarintField(2, FILE_TYPE_ANNOTATED_PAGE_CONTENT),
      encodeVarintField(3, FILE_SOURCE_BROWSER_CONTEXT),
      encodeStringField(4, APC_MIME_TYPE),
    ]);
    attachmentFields.push(encodeBytesField(1, blobProto));
  }
  attachmentFields.push(encodeStringField(2, APC_ATTACHMENT_NAME));
  attachmentFields.push(encodeBytesField(10, encryptionMetadata));

  if (!params.scottyBlobId) {
    // FileRawContents: file_bytes = 1, mime_type = 2, file_source = 3 (7).
    const fileRawContents = concatBytes([
      encodeBytesField(1, params.encryptedBytes),
      encodeStringField(2, APC_MIME_TYPE),
      encodeVarintField(3, FILE_SOURCE_BROWSER_CONTEXT),
    ]);
    attachmentFields.push(encodeBytesField(11, fileRawContents));
  }

  // WebProcessFileRequest: attachment = 1.
  return encodeBytesField(1, concatBytes(attachmentFields));
}

class AuthRequiredError extends Error {
  constructor(message: string) {
    super(message);
    this.name = 'AuthRequiredError';
  }
}

interface ProtoField {
  fieldNumber: number;
  wireType: number;
  varintValue?: number;
  bytesValue?: Uint8Array;
}

// Decodes an unsigned 64-bit protobuf varint into its low 32 bits. Tracks
// `overflowUint32` separately so callers can reject >32-bit tags and lengths
// while still allowing 10-byte sign-extended negative `int32` varints (such as
// `google.rpc.Status.code`) to be narrowed back via `| 0`.
function readVarint(buf: Uint8Array, start: number): {
  value: number,
  overflowUint32: boolean,
  nextOffset: number,
} {
  let result = 0;
  let overflowUint32 = false;
  let shift = 0;
  let offset = start;
  while (offset < buf.length) {
    const byte = buf[offset++]!;
    if (shift < 28) {
      result = (result | ((byte & 0x7f) << shift)) >>> 0;
    } else if (shift === 28) {
      if ((byte & 0x70) !== 0) {
        overflowUint32 = true;
      }
      result = (result | ((byte & 0x0f) << 28)) >>> 0;
    } else {
      if (shift === 63 && (byte & 0xfe) !== 0) {
        throw new Error('Malformed protobuf varint');
      }
      if ((byte & 0x7f) !== 0) {
        overflowUint32 = true;
      }
    }
    if ((byte & 0x80) === 0) {
      return {value: result, overflowUint32, nextOffset: offset};
    }
    shift += 7;
  }
  throw new Error('Truncated protobuf varint');
}

function decodeProtoFields(buf: Uint8Array): ProtoField[] {
  const fields: ProtoField[] = [];
  let offset = 0;
  while (offset < buf.length) {
    const tagInfo = readVarint(buf, offset);
    offset = tagInfo.nextOffset;
    const fieldNumber = tagInfo.value >>> 3;
    const wireType = tagInfo.value & 0x07;
    if (tagInfo.overflowUint32 || fieldNumber === 0) {
      throw new Error('Invalid protobuf field tag');
    }
    if (wireType === 0) {
      const valInfo = readVarint(buf, offset);
      offset = valInfo.nextOffset;
      fields.push({fieldNumber, wireType, varintValue: valInfo.value});
    } else if (wireType === 1) {
      if (offset + 8 > buf.length) {
        throw new Error('Truncated 64-bit protobuf field');
      }
      offset += 8;
    } else if (wireType === 2) {
      const lenInfo = readVarint(buf, offset);
      offset = lenInfo.nextOffset;
      if (lenInfo.overflowUint32 || lenInfo.value > buf.length - offset) {
        throw new Error('Truncated length-delimited protobuf field');
      }
      const end = offset + lenInfo.value;
      fields.push({
        fieldNumber,
        wireType,
        bytesValue: buf.subarray(offset, end),
      });
      offset = end;
    } else if (wireType === 5) {
      if (offset + 4 > buf.length) {
        throw new Error('Truncated 32-bit protobuf field');
      }
      offset += 4;
    } else {
      throw new Error(`Unsupported protobuf wire type: ${wireType}`);
    }
  }
  return fields;
}

function isProtobufContentType(contentType: string|null): boolean {
  const mediaType = contentType?.split(';', 1)[0]?.trim().toLowerCase();
  return mediaType === 'application/x-protobuf';
}

async function readResponseBytesWithLimit(
    response: Response, maxBytes: number): Promise<Uint8Array> {
  if (!response.body) {
    const buf = new Uint8Array(await response.arrayBuffer());
    if (buf.byteLength > maxBytes) {
      throw new Error('ProcessFile response exceeded size limit');
    }
    return buf;
  }
  const reader = response.body.getReader();
  const chunks: Uint8Array[] = [];
  let totalBytes = 0;
  try {
    while (true) {
      const {done, value} = await reader.read();
      if (done) {
        break;
      }
      if (value && value.byteLength > 0) {
        totalBytes += value.byteLength;
        if (totalBytes > maxBytes) {
          await reader.cancel().catch(() => {});
          throw new Error('ProcessFile response exceeded size limit');
        }
        chunks.push(value);
      }
    }
  } finally {
    reader.releaseLock();
  }
  return concatBytes(chunks);
}

// Decodes `google.rpc.Status.code` (field 1, signed int32 varint) from a
// serialized `google.rpc.Status` message. Returns `undefined` if field 1 is
// omitted (proto3 default OK = 0). Validates wire types on known `Status`
// fields (`code = 1`, `message = 2`, `details = 3`).
function parseRpcStatusCode(buf: Uint8Array): number|undefined {
  let code: number|undefined;
  for (const field of decodeProtoFields(buf)) {
    if (field.fieldNumber === 1) {
      if (field.wireType !== 0 || field.varintValue === undefined) {
        throw new Error('Invalid google.rpc.Status code wire type');
      }
      code = field.varintValue | 0;
    } else if (field.fieldNumber === 2 || field.fieldNumber === 3) {
      if (field.wireType !== 2) {
        throw new Error('Invalid google.rpc.Status field wire type');
      }
    }
  }
  return code;
}

// Best-effort extraction of `google.rpc.Status.code` from a non-200
// OnePlatform ESF `application/x-protobuf` error body, which may be either a
// bare `google.rpc.Status` (field 1 varint) or a `google.rpc.StreamBody`
// carrying `status` (field 2 bytes).
function tryExtractErrorRpcStatusCode(body: Uint8Array): number|undefined {
  if (body.length === 0) {
    return undefined;
  }
  try {
    const fields = decodeProtoFields(body);
    let bareStatusCode: number|undefined;
    let hasStreamBodyField = false;
    let hasStatusDetailsField = false;
    let streamStatusCode: number|undefined;
    for (const field of fields) {
      if (field.fieldNumber === 1) {
        if (field.wireType === 0 && field.varintValue !== undefined) {
          bareStatusCode = field.varintValue | 0;
        } else if (field.wireType === 2) {
          hasStreamBodyField = true;
        } else {
          return undefined;
        }
      } else if (field.fieldNumber === 2) {
        // Field 2 is length-delimited in both `google.rpc.Status` (`message`)
        // and `google.rpc.StreamBody` (`status`).
        if (field.wireType !== 2) {
          return undefined;
        }
      } else if (field.fieldNumber === 3) {
        if (field.wireType !== 2) {
          return undefined;
        }
        hasStatusDetailsField = true;
      } else if (field.fieldNumber === 15) {
        if (field.wireType !== 2) {
          return undefined;
        }
        hasStreamBodyField = true;
      }
    }
    if (bareStatusCode !== undefined) {
      // Reject conflicting wire shapes that mix bare Status and StreamBody.
      return hasStreamBodyField ? undefined : bareStatusCode;
    }
    if (hasStatusDetailsField) {
      // Either a bare `google.rpc.Status` with omitted `code` (OK = 0) and
      // `details`, or a conflicting shape mixing `Status` and `StreamBody`.
      return undefined;
    }
    for (const field of fields) {
      if (field.fieldNumber === 2 && field.wireType === 2 && field.bytesValue) {
        const code = parseRpcStatusCode(field.bytesValue);
        if (code !== undefined) {
          streamStatusCode = code;
        }
      }
    }
    return streamStatusCode;
  } catch {
    return undefined;
  }
}

// Parses a OnePlatform ESF `$rpc` server-streaming `google.rpc.StreamBody`
// response containing serialized `WebProcessFileResponse` messages:
//   field 1 (repeated bytes): `messages` (serialized `WebProcessFileResponse`)
//   field 2 (bytes): optional trailing/mid-stream `google.rpc.Status`
//   field 15 (repeated bytes): ESF `noop` keepalive/padding (ignored)
function parseWebProcessFileStreamBody(body: Uint8Array): {
  referenceId?: string,
  cacheKey?: string,
  blobId?: string,
} {
  const messages: Uint8Array[] = [];
  let streamStatusCode: number|undefined;

  for (const field of decodeProtoFields(body)) {
    if (field.fieldNumber === 1) {
      if (field.wireType !== 2 || !field.bytesValue) {
        throw new Error('Invalid StreamBody messages field wire type');
      }
      messages.push(field.bytesValue);
    } else if (field.fieldNumber === 2) {
      if (field.wireType !== 2 || !field.bytesValue) {
        throw new Error('Invalid StreamBody status field wire type');
      }
      const code = parseRpcStatusCode(field.bytesValue);
      if (code !== undefined) {
        streamStatusCode = code;
      }
    }
    // Ignore field 15 (`noop` keepalive/padding) and any unknown fields.
  }

  if (streamStatusCode === RPC_STATUS_UNAUTHENTICATED) {
    throw new AuthRequiredError('ProcessFile StreamBody UNAUTHENTICATED (16)');
  }
  if (streamStatusCode !== undefined && streamStatusCode !== 0) {
    throw new Error(`ProcessFile StreamBody error status: ${streamStatusCode}`);
  }

  let referenceId: string|undefined;
  let cacheKey: string|undefined;
  let blobId: string|undefined;
  let sawSuccessStatus = false;

  for (const messageBytes of messages) {
    for (const field of decodeProtoFields(messageBytes)) {
      if (field.fieldNumber === 1 && field.bytesValue) {
        // FileAttachment: file_id = 1 (FileID: blob_id = 11 -> BlobID:
        // blob_id = 1), status = 5 (util.StatusProto), reference_id = 6.
        for (const attField of decodeProtoFields(field.bytesValue)) {
          if (attField.fieldNumber === 1 && attField.bytesValue) {
            for (const fileIdField of decodeProtoFields(attField.bytesValue)) {
              if (fileIdField.fieldNumber === 11 && fileIdField.bytesValue) {
                for (const blobIdField of decodeProtoFields(
                         fileIdField.bytesValue)) {
                  if (blobIdField.fieldNumber === 1 && blobIdField.bytesValue) {
                    const decoded = utf8Decoder.decode(blobIdField.bytesValue);
                    if (decoded) {
                      blobId = decoded;
                    }
                  }
                }
              }
            }
          } else if (attField.fieldNumber === 5 && attField.bytesValue) {
            // util.StatusProto: code = 1, canonical_code = 6.
            let statusCode = 0;
            let canonicalCode = 0;
            for (const statusField of decodeProtoFields(attField.bytesValue)) {
              if (statusField.fieldNumber === 1 &&
                  statusField.varintValue !== undefined) {
                statusCode = statusField.varintValue | 0;
              } else if (
                  statusField.fieldNumber === 6 &&
                  statusField.varintValue !== undefined) {
                canonicalCode = statusField.varintValue | 0;
              }
            }
            if (statusCode !== 0 || canonicalCode !== 0) {
              throw new Error(
                  'ProcessFile FileAttachment error status: ' +
                  `${statusCode || canonicalCode}`);
            }
          } else if (attField.fieldNumber === 6 && attField.bytesValue) {
            const decoded = utf8Decoder.decode(attField.bytesValue);
            if (decoded) {
              referenceId = decoded;
            }
          }
        }
      } else if (field.fieldNumber === 3 && field.varintValue !== undefined) {
        // The backend emits intermediate stream messages with `UNSPECIFIED` (0)
        // or `IN_PROGRESS` (2) before the terminal `SUCCESS` (1) message.
        if (field.varintValue === PROCESSING_STATUS_SUCCESS) {
          sawSuccessStatus = true;
        } else if (
            field.varintValue !== PROCESSING_STATUS_IN_PROGRESS &&
            field.varintValue !== PROCESSING_STATUS_UNSPECIFIED) {
          throw new Error(
              'ProcessFile returned unexpected ProcessingStatus: ' +
              `${field.varintValue}`);
        }
      } else if (field.fieldNumber === 4 && field.bytesValue) {
        // ProcessedFileData: cache_key = 1.
        for (const pfdField of decodeProtoFields(field.bytesValue)) {
          if (pfdField.fieldNumber === 1 && pfdField.bytesValue) {
            const decoded = utf8Decoder.decode(pfdField.bytesValue);
            if (decoded) {
              cacheKey = decoded;
            }
          }
        }
      }
    }
  }

  if (!sawSuccessStatus || (!referenceId && !cacheKey && !blobId)) {
    throw new Error('Incomplete ProcessFile StreamBody response');
  }
  return {referenceId, cacheKey, blobId};
}

function assertHttpsUploadUrl(rawUrl: string): void {
  const parsed = URL.parse(rawUrl);
  if (!parsed || parsed.protocol !== 'https:' || parsed.username !== '' ||
      parsed.password !== '') {
    throw new Error('Invalid upload endpoint URL');
  }
}

function parseScottyBlobId(response: Response, bodyText: string): string {
  const headerBlobId = response.headers.get('x-goog-upload-blob-id') ??
      response.headers.get('x-guploader-customer-blob-id') ??
      response.headers.get('x-goog-blob-id') ??
      response.headers.get('x-goog-upload-header-blob-id');
  if (headerBlobId && headerBlobId.trim().length > 0) {
    return headerBlobId.trim();
  }

  const trimmed = bodyText.trim();
  if (trimmed.length === 0) {
    throw new Error('Empty Scotty upload response');
  }

  if (trimmed.startsWith('{')) {
    let parsed: unknown;
    try {
      parsed = JSON.parse(trimmed);
    } catch {
      throw new Error('Malformed Scotty JSON upload response');
    }
    if (isRecord(parsed)) {
      const sessionStatus = parsed['sessionStatus'];
      const additionalInfo =
          isRecord(sessionStatus) ? sessionStatus['additionalInfo'] : undefined;
      const rupioInfo = isRecord(additionalInfo) ?
          additionalInfo['uploader_service.GoogleRupioAdditionalInfo'] :
          undefined;
      const completionInfo =
          isRecord(rupioInfo) ? rupioInfo['completionInfo'] : undefined;
      const customerInfo = isRecord(completionInfo) ?
          completionInfo['customerSpecificInfo'] :
          undefined;
      const rupioBlobId =
          isRecord(customerInfo) ? customerInfo['blobId'] : undefined;
      if (typeof rupioBlobId === 'string' && rupioBlobId.length > 0) {
        return rupioBlobId;
      }
      const directBlobId = parsed['blobId'];
      if (typeof directBlobId === 'string' && directBlobId.length > 0) {
        return directBlobId;
      }
    }
    throw new Error('Missing Scotty blobId in JSON upload response');
  }

  // Multiverse Push (`push.clients6.google.com/upload/`) returns the Blobstore
  // path (for example `/contrib_service/ttl_1d/...`) as plain text.
  if (!trimmed.startsWith('<') && !/\s/.test(trimmed)) {
    return trimmed;
  }

  throw new Error('Missing Scotty blobId in upload response');
}

async function uploadToScottyOnce(
    scottyUrl: string, authToken: string, encryptedBytes: Uint8Array,
    outerSignal?: AbortSignal): Promise<string> {
  assertHttpsUploadUrl(scottyUrl);
  const response = await fetch(scottyUrl, {
    method: 'POST',
    credentials: 'omit',
    redirect: 'error',
    signal: buildFetchSignal(outerSignal),
    headers: {
      'Authorization': `Bearer ${authToken}`,
      'Content-Type': 'application/octet-stream',
      'Push-ID': SCOTTY_PUSH_ID,
      'X-Tenant-Id': SCOTTY_TENANT_ID,
      'X-Goog-Upload-Protocol': 'raw',
      'X-Goog-Upload-File-Name': APC_ATTACHMENT_NAME,
    },
    body: encryptedBytes as BodyInit,
  });
  if (response.status === 401) {
    throw new AuthRequiredError('Scotty HTTP 401');
  }
  if (!response.ok) {
    throw new Error(`Scotty upload failed with HTTP ${response.status}`);
  }
  const bodyText = await response.text();
  return parseScottyBlobId(response, bodyText);
}

async function sendProcessFileOnce(
    rpcUrl: string, authToken: string, requestProto: Uint8Array,
    outerSignal?: AbortSignal): Promise<{
  referenceId?: string,
  cacheKey?: string,
  blobId?: string,
}> {
  assertHttpsUploadUrl(rpcUrl);
  const response = await fetch(rpcUrl, {
    method: 'POST',
    credentials: 'omit',
    redirect: 'error',
    signal: buildFetchSignal(outerSignal),
    headers: {
      'Authorization': `Bearer ${authToken}`,
      'Content-Type': 'application/x-protobuf',
      'Accept': 'application/x-protobuf',
    },
    body: requestProto as BodyInit,
  });
  if (response.status === 401) {
    await response.body?.cancel().catch(() => {});
    throw new AuthRequiredError('ProcessFile HTTP 401');
  }
  const contentType = response.headers.get('content-type');
  const isProtoResponse = isProtobufContentType(contentType);
  if (!response.ok) {
    if (!isProtoResponse) {
      await response.body?.cancel().catch(() => {});
      throw new Error(`ProcessFile failed with HTTP ${response.status}`);
    }
    const responseBytes = await readResponseBytesWithLimit(
        response, MAX_PROCESS_FILE_RESPONSE_BYTES);
    const errorCode = tryExtractErrorRpcStatusCode(responseBytes);
    if (errorCode === RPC_STATUS_UNAUTHENTICATED) {
      throw new AuthRequiredError(
          `ProcessFile HTTP ${response.status} UNAUTHENTICATED (16)`);
    }
    throw new Error(
        errorCode !== undefined && errorCode !== 0 ?
            `ProcessFile failed with HTTP ${response.status} ` +
                `(rpc status ${errorCode})` :
            `ProcessFile failed with HTTP ${response.status}`);
  }
  // Allow an omitted Content-Type on HTTP 200 (some test/proxy responses omit
  // it), whereas non-200 above requires an explicit `application/x-protobuf`
  // header so HTML/plain-text error pages are never parsed as protobuf.
  if (contentType !== null && !isProtoResponse) {
    await response.body?.cancel().catch(() => {});
    throw new Error('Unexpected ProcessFile Content-Type');
  }
  const responseBytes = await readResponseBytesWithLimit(
      response, MAX_PROCESS_FILE_RESPONSE_BYTES);
  return parseWebProcessFileStreamBody(responseBytes);
}

async function executeUploadWithAuthRetry(
    documentId: string, encryptedBytes: Uint8Array,
    serializedKeysetBytes: Uint8Array, outerSignal?: AbortSignal): Promise<{
  referenceId?: string,
  cacheKey?: string,
  blobId?: string,
}> {
  let scottyBlobId: string|undefined;
  let failedToken: string|undefined;
  for (let attempt = 0; attempt < 2; attempt++) {
    if (outerSignal?.aborted) {
      throw outerSignal.reason ??
          new DOMException('Upload aborted', 'AbortError');
    }
    const config = await chrome.glicPrivate.getContextUploadConfig(
        documentId, failedToken);
    if (outerSignal?.aborted) {
      throw outerSignal.reason ??
          new DOMException('Upload aborted', 'AbortError');
    }
    try {
      if (!scottyBlobId &&
          encryptedBytes.byteLength > INLINE_UPLOAD_MAX_BYTES) {
        scottyBlobId = await uploadToScottyOnce(
            config.uploadScottyUrl, config.authToken, encryptedBytes,
            outerSignal);
      }
      const requestProto = buildWebProcessFileRequest({
        encryptedBytes,
        serializedKeysetBytes,
        scottyBlobId,
      });
      const result = await sendProcessFileOnce(
          config.uploadGrpcUrl, config.authToken, requestProto, outerSignal);
      return {
        referenceId: result.referenceId,
        cacheKey: result.cacheKey,
        blobId: result.blobId ?? scottyBlobId,
      };
    } catch (err) {
      if (attempt === 0 && err instanceof AuthRequiredError &&
          !outerSignal?.aborted) {
        failedToken = config.authToken;
        continue;
      }
      throw err;
    }
  }
  throw new Error('Exhausted ProcessFile auth retries');
}

function getSessionCacheKey(documentId: string, tabId: string): string {
  return `${SESSION_KEY_PREFIX}${documentId}:${tabId}`;
}

async function sweepExpiredSessionCacheEntries(): Promise<void> {
  try {
    const allEntries = await chrome.storage.session.get(undefined);
    const now = Date.now();
    const expiredKeys: string[] = [];
    for (const [key, rawVal] of Object.entries(allEntries)) {
      if (!key.startsWith(SESSION_KEY_PREFIX)) {
        continue;
      }
      if (!isRecord(rawVal) || typeof rawVal['uploadedAtMs'] !== 'number' ||
          now - rawVal['uploadedAtMs'] >= CACHE_TTL_MS) {
        expiredKeys.push(key);
      }
    }
    if (expiredKeys.length > 0) {
      await chrome.storage.session.remove(expiredKeys);
    }
  } catch {
    // Ignore session storage errors during best-effort cleanup.
  }
}

async function writeCachedUploadSafely(
    documentId: string, tabId: string, startEpoch: number,
    startTabGeneration: number, entry: CachedTabUploadEntry): Promise<void> {
  const storageKey = getSessionCacheKey(documentId, tabId);
  await enqueueDocumentStorageOp(documentId, async () => {
    if (!isTabStateCurrent(documentId, tabId, startEpoch, startTabGeneration)) {
      return;
    }
    try {
      await chrome.storage.session.set({[storageKey]: entry});
    } catch {
      await sweepExpiredSessionCacheEntries();
      if (!isTabStateCurrent(
              documentId, tabId, startEpoch, startTabGeneration)) {
        return;
      }
      try {
        await chrome.storage.session.set({[storageKey]: entry});
      } catch {
        // Never fail an already-completed upload if session quota is full.
      }
    }
  });
}

async function readValidCachedUpload(
    documentId: string, tabId: string,
    sha256Hex: string): Promise<CachedTabUploadEntry|null> {
  const storageKey = getSessionCacheKey(documentId, tabId);
  let stored: Record<string, unknown>;
  try {
    stored = await chrome.storage.session.get(storageKey);
  } catch {
    return null;
  }
  const candidate = stored[storageKey];
  if (!isRecord(candidate)) {
    return null;
  }
  if (candidate['sha256Hex'] !== sha256Hex ||
      typeof candidate['serializedKeyset'] !== 'string' ||
      typeof candidate['uploadedAtMs'] !== 'number') {
    return null;
  }
  if (Date.now() - candidate['uploadedAtMs'] >= CACHE_TTL_MS) {
    void chrome.storage.session.remove(storageKey).catch(() => {});
    return null;
  }
  return {
    sha256Hex,
    ...(typeof candidate['referenceId'] === 'string' ?
            {referenceId: candidate['referenceId']} :
            {}),
    ...(typeof candidate['cacheKey'] === 'string' ?
            {cacheKey: candidate['cacheKey']} :
            {}),
    ...(typeof candidate['blobId'] === 'string' ?
            {blobId: candidate['blobId']} :
            {}),
    serializedKeyset: candidate['serializedKeyset'],
    uploadedAtMs: candidate['uploadedAtMs'],
  };
}

async function uploadOrReuseSingleTab(
    documentId: string, tabId: string, forceUpload: boolean,
    outerSignal?: AbortSignal): Promise<SingleTabUploadResult> {
  const startEpoch = getOrInitDocumentEpoch(documentId);
  const startTabGeneration = getOrInitTabGeneration(documentId, tabId);
  const contextResult = await chrome.glicPrivate.getContextFromTab(
      documentId, tabId, {annotatedPageContent: true, maxMetaTags: 256});
  if (!isTabStateCurrent(documentId, tabId, startEpoch, startTabGeneration)) {
    return {kind: 'invalidated'};
  }
  const apcBuffer = contextResult.annotatedPageData?.annotatedPageContent;
  if (!apcBuffer || apcBuffer.byteLength === 0) {
    return {kind: 'empty'};
  }

  const apcBytes = new Uint8Array(apcBuffer);
  const sha256Hex = await computeSha256Hex(apcBytes);
  if (!isTabStateCurrent(documentId, tabId, startEpoch, startTabGeneration)) {
    return {kind: 'invalidated'};
  }

  if (!forceUpload) {
    const cached = await readValidCachedUpload(documentId, tabId, sha256Hex);
    if (!isTabStateCurrent(documentId, tabId, startEpoch, startTabGeneration)) {
      return {kind: 'invalidated'};
    }
    if (cached) {
      return {kind: 'cached', entry: cached};
    }
  }

  const inFlightKey = `${documentId}:${tabId}:${sha256Hex}`;
  const existingInFlight =
      !forceUpload ? inFlightUploads.get(inFlightKey) : undefined;
  if (existingInFlight) {
    const entry = outerSignal ?
        await raceWithAbortSignal(existingInFlight, outerSignal, () => null) :
        await existingInFlight;
    if (!isTabStateCurrent(documentId, tabId, startEpoch, startTabGeneration)) {
      return {kind: 'invalidated'};
    }
    if (!entry) {
      return {kind: 'empty'};
    }
    return {kind: 'cached', entry};
  }

  const tabAbortController = new AbortController();
  trackTabAbortController(documentId, tabId, tabAbortController);
  const uploadSignal = outerSignal ?
      AbortSignal.any([outerSignal, tabAbortController.signal]) :
      tabAbortController.signal;

  const uploadPromise = (async(): Promise<CachedTabUploadEntry|null> => {
    try {
      const {encryptedBytes, serializedKeysetBytes, serializedKeysetBase64} =
          await encryptApcWithTinkAesGcm(apcBytes);
      if (!isTabStateCurrent(
              documentId, tabId, startEpoch, startTabGeneration)) {
        return null;
      }
      const uploaded = await executeUploadWithAuthRetry(
          documentId, encryptedBytes, serializedKeysetBytes, uploadSignal);
      if (!isTabStateCurrent(
              documentId, tabId, startEpoch, startTabGeneration)) {
        return null;
      }
      const entry: CachedTabUploadEntry = {
        sha256Hex,
        ...(uploaded.referenceId ? {referenceId: uploaded.referenceId} : {}),
        ...(uploaded.cacheKey ? {cacheKey: uploaded.cacheKey} : {}),
        ...(uploaded.blobId ? {blobId: uploaded.blobId} : {}),
        serializedKeyset: serializedKeysetBase64,
        uploadedAtMs: Date.now(),
      };
      await writeCachedUploadSafely(
          documentId, tabId, startEpoch, startTabGeneration, entry);
      return isTabStateCurrent(
                 documentId, tabId, startEpoch, startTabGeneration) ?
          entry :
          null;
    } catch (err) {
      if (tabAbortController.signal.aborted ||
          !isTabStateCurrent(
              documentId, tabId, startEpoch, startTabGeneration)) {
        return null;
      }
      throw err;
    } finally {
      untrackTabAbortController(documentId, tabId, tabAbortController);
    }
  })();

  inFlightUploads.set(inFlightKey, uploadPromise);
  try {
    const entry = await uploadPromise;
    if (!isTabStateCurrent(documentId, tabId, startEpoch, startTabGeneration)) {
      return {kind: 'invalidated'};
    }
    if (!entry) {
      return {kind: 'empty'};
    }
    return {kind: 'uploaded', entry};
  } finally {
    if (inFlightUploads.get(inFlightKey) === uploadPromise) {
      inFlightUploads.delete(inFlightKey);
    }
  }
}

function isTerminalUnpinnedOrIneligibleError(err: unknown): boolean {
  const msg = err instanceof Error ? err.message : String(err);
  return msg.includes('tab-not-pinned') || msg.includes('tab-not-eligible') ||
      msg.includes('Invalid tabId') || msg.includes('local-no-active-tab') ||
      msg.includes('local-invalid-document-id') ||
      msg.includes('local-account-mismatch') || msg.includes('local-glic-');
}

function toAttachmentContent(entry: CachedTabUploadEntry):
    SharedTabAttachmentContent {
  return {
    name: APC_ATTACHMENT_NAME,
    ...(entry.referenceId ? {referenceId: entry.referenceId} : {}),
    encryptionMetadata: {
      isEncrypted: true,
      serializedKeyset: entry.serializedKeyset,
    },
    blob: {
      ...(entry.blobId ? {blobId: entry.blobId} : {}),
      fileType: 'FILE_TYPE_ANNOTATED_PAGE_CONTENT',
      mimeType: APC_MIME_TYPE,
      fileSource: 'FILE_SOURCE_BROWSER_CONTEXT',
      ...(entry.cacheKey ? {cacheKey: entry.cacheKey} : {}),
    },
  };
}

export async function preuploadBrowserContext(
    documentId: string,
    forceUpload: boolean): Promise<PreuploadBrowserContextResponse> {
  const pinnedTabs = await chrome.glicPrivate.getPinnedTabs(documentId);
  if (pinnedTabs.length === 0) {
    return {status: 'empty'};
  }

  let anyUploaded = false;
  let anyCached = false;
  await Promise.all(pinnedTabs.map(async tab => {
    try {
      const result =
          await uploadOrReuseSingleTab(documentId, tab.tabId, forceUpload);
      if (result.kind === 'cached') {
        anyCached = true;
      } else if (result.kind === 'uploaded') {
        anyUploaded = true;
      }
    } catch {
      // Fail open per tab during background preupload.
    }
  }));

  if (anyUploaded) {
    return {status: 'uploaded'};
  }
  if (anyCached) {
    return {status: 'cached'};
  }
  return {status: 'empty'};
}

export async function createBrowserContext(documentId: string):
    Promise<CreateBrowserContextResponse> {
  const startEpoch = getOrInitDocumentEpoch(documentId);
  const pinnedTabs = await chrome.glicPrivate.getPinnedTabs(documentId);
  if (pinnedTabs.length === 0 || !isEpochCurrent(documentId, startEpoch)) {
    return {};
  }

  const deadlineController = new AbortController();
  const deadlineTimer = setTimeout(() => {
    deadlineController.abort(new DOMException(
        'createBrowserContext deadline exceeded', 'TimeoutError'));
  }, createContextDeadlineMs);

  let modelQualityClientId: string|undefined;
  let maybeSharedTabs: Array<SharedTabEntry|null>;
  try {
    [modelQualityClientId, maybeSharedTabs] = await Promise.all([
      raceWithAbortSignal(
          chrome.glicPrivate.getModelQualityClientId(documentId)
              .catch(() => undefined),
          deadlineController.signal, () => undefined),
      Promise.all(pinnedTabs.map(
          async(tab):
              Promise<SharedTabEntry|null> => {
                const baseEntry: SharedTabEntry = {
                  tabId: tab.tabId,
                  ...(tab.title ? {title: tab.title} : {}),
                };
                try {
                  const result = await raceWithAbortSignal(
                      uploadOrReuseSingleTab(
                          documentId, tab.tabId, /*forceUpload=*/ false,
                          deadlineController.signal),
                      deadlineController.signal,
                      (): SingleTabUploadResult => ({kind: 'empty'}));
                  if (result.kind === 'invalidated') {
                    return null;
                  }
                  if (result.kind === 'empty') {
                    return baseEntry;
                  }
                  return {
                    ...baseEntry,
                    content: toAttachmentContent(result.entry),
                  };
                } catch (err) {
                  if (isTerminalUnpinnedOrIneligibleError(err)) {
                    return null;
                  }
                  // Fail open per tab for transient extraction/network/timeout
                  // failures on an otherwise pinned, eligible tab (for example,
                  // chrome://newtab/).
                  return baseEntry;
                }
              })),
    ]);
  } finally {
    clearTimeout(deadlineTimer);
  }

  if (!isEpochCurrent(documentId, startEpoch)) {
    return {};
  }

  let sharedTabs = maybeSharedTabs.filter(
      (entry): entry is SharedTabEntry => entry !== null);
  if (sharedTabs.length === 0) {
    return {};
  }

  // Re-verify against live pinned tabs so a tab unpinned mid-upload (even
  // without a connected port) is never returned in `sharedTabs`.
  try {
    const currentPinnedTabs =
        await chrome.glicPrivate.getPinnedTabs(documentId);
    if (!isEpochCurrent(documentId, startEpoch)) {
      return {};
    }
    const currentPinnedTabIds = new Set(currentPinnedTabs.map(t => t.tabId));
    sharedTabs =
        sharedTabs.filter(entry => currentPinnedTabIds.has(entry.tabId));
  } catch (err) {
    if (isTerminalUnpinnedOrIneligibleError(err)) {
      return {};
    }
  }

  if (sharedTabs.length === 0) {
    return {};
  }

  return {
    browserContext: {
      ...(modelQualityClientId ? {modelQualityClientId} : {}),
      sharedTabs,
    },
  };
}

export async function evictTabUploadCache(
    documentId: string, tabIds: string[]): Promise<void> {
  if (tabIds.length === 0) {
    return;
  }
  const storageKeys: string[] = [];
  for (const tabId of tabIds) {
    // Delete the per-tab generation synchronously; because `nextStateVersion`
    // is strictly monotonic (>= 1), any in-flight upload for `(documentId,
    // tabId)` fails `isTabStateCurrent()` without risking ABA or map leaks.
    tabGenerations.delete(getTabKey(documentId, tabId));
    abortActiveUploadsForTab(documentId, tabId, 'Tab unpinned');
    const inFlightPrefix = `${documentId}:${tabId}:`;
    for (const key of Array.from(inFlightUploads.keys())) {
      if (key.startsWith(inFlightPrefix)) {
        inFlightUploads.delete(key);
      }
    }
    storageKeys.push(getSessionCacheKey(documentId, tabId));
  }
  await enqueueDocumentStorageOp(documentId, async () => {
    try {
      await chrome.storage.session.remove(storageKeys);
    } catch {
      // Ignore session storage errors during eviction.
    }
  });
}

export async function resetUploaderStateForDocument(documentId: string):
    Promise<void> {
  // Delete the document epoch and per-tab generations synchronously; because
  // `nextStateVersion` is strictly monotonic (>= 1), any pre-reset upload fails
  // `isEpochCurrent()` even if the document later reconnects, without leaking
  // stale entries in `documentEpochs`.
  documentEpochs.delete(documentId);
  abortActiveUploadsForDocument(documentId, 'Document uploader state reset');
  const inFlightPrefix = `${documentId}:`;
  for (const key of Array.from(inFlightUploads.keys())) {
    if (key.startsWith(inFlightPrefix)) {
      inFlightUploads.delete(key);
    }
  }
  for (const key of Array.from(tabGenerations.keys())) {
    if (key.startsWith(inFlightPrefix)) {
      tabGenerations.delete(key);
    }
  }
  const docPrefix = `${SESSION_KEY_PREFIX}${documentId}:`;
  await enqueueDocumentStorageOp(documentId, async () => {
    try {
      const allEntries = await chrome.storage.session.get(undefined);
      const keysToRemove =
          Object.keys(allEntries).filter(key => key.startsWith(docPrefix));
      if (keysToRemove.length > 0) {
        await chrome.storage.session.remove(keysToRemove);
      }
    } catch {
      // Ignore session storage errors during reset.
    }
  });
}
