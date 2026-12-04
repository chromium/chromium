// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {StringUtil} from '/common/string_util.js';
import {TestImportManager} from '/common/testing/test_import_manager.js';

export {};

interface TenjiData {
  wrapperJs: ArrayBuffer|Uint8Array;
  wasm: ArrayBuffer;
}

interface InitMessage {
  type: 'init';
  tenjiData: TenjiData;
}

interface TranslateMessage {
  type: 'translate';
  text: string;
}

interface TranslateResult {
  ok: boolean;
  value: string;
  delete(): void;
}

interface BackTranslateResult {
  ok: boolean;
  value: string;
  delete(): void;
}

interface OffsetMap {
  Copy(bytes: number): void;
  MapForward(aoffset: number): number;
  MapBack(aprimeoffset: number): number;
  delete(): void;  // Emscripten bound classes need to be freed manually
}

interface InitResponse {
  type: 'init';
  error?: string;
}

interface TranslateResponse {
  type: 'translate';
  value?: string;
  error?: string;
  textToBraille?: number[];
  brailleToText?: number[];
}

interface BackTranslateMessage {
  type: 'backTranslate';
  tenjiString: string;
}

interface BackTranslateResponse {
  type: 'backTranslate';
  value?: string;
  error?: string;
}

interface ConvertMessage {
  type: 'convert';
  reading: string;
  maxCandidates: number;
}

interface ConvertResponse {
  type: 'convert';
  candidates?: string[];
  error?: string;
}

// The bindings for a std::vector<std::string> returned by an Embind-bound
// function. Must be freed manually (see handleConvertMessage_ below) to
// avoid leaking memory in the sandbox.
interface EmbindStringVector {
  size(): number;
  get(index: number): string;
  delete(): void;
}

interface TenjiModule {
  ToTenji(text: string): TranslateResult;
  ToTenjiWithOffsetMap(text: string, map: OffsetMap): TranslateResult;
  TenjiToHiragana(tenji: string): BackTranslateResult;
  OffsetMap: new() => OffsetMap;
  // Kana-to-kanji conversion via the Mozc engine, compiled into this same
  // WASM module alongside the Tenji translation library.
  MozcConvertHiraganaToKanji(readingUtf8: string, maxCandidates: number):
      EmbindStringVector;
}

declare global {
  interface Window {
    loadTenjiWasm(options: {
      instantiateWasm:
          (imports: WebAssembly.Imports,
           successCallback:
               (instance: WebAssembly.Instance,
                module?: WebAssembly.Module) => void) => WebAssembly.Exports,
    }): Promise<TenjiModule>;
  }
}

let postToParent: (msg: object) => void = (msg) =>
    window.parent.postMessage(msg, '*');

function initResponse(error?: string): InitResponse {
  return {type: 'init', error};
}

function translateResponse(
    value?: string, error?: string, textToBraille?: number[],
    brailleToText?: number[]): TranslateResponse {
  return {type: 'translate', value, error, textToBraille, brailleToText};
}

function errorToMessage(error: unknown): string {
  return error instanceof Error ? error.message : String(error);
}

let tenjiModule: TenjiModule|null = null;

function evalWrapperJs_(wrapperJs: ArrayBuffer|Uint8Array): void {
  const indirectEval = eval;
  const script = new TextDecoder().decode(wrapperJs);
  try {
    indirectEval(script);
  } catch (error) {
    throw new Error(
        'Failed to evaluate Tenji wrapper JS: ' + errorToMessage(error));
  }
}

async function instantiateTenjiModule_(
    loadTenjiWasm: Window['loadTenjiWasm'],
    wasm: ArrayBuffer|null): Promise<TenjiModule> {
  // Use `instantiateWasm` (and omit `wasmBinary`) so both older and newer
  // Emscripten DLC wrappers instantiate directly from the transferred
  // ArrayBuffer without fetch(), and without pinning the raw ~60 MiB
  // ArrayBuffer on `Module.wasmBinary` or Emscripten's closure-local
  // `var wasmBinary`.
  let rejectInstantiate: ((reason: unknown) => void)|null = null;
  const instantiateError = new Promise<never>((_resolve, reject) => {
    rejectInstantiate = reject;
  });
  const moduleOptions: {
    instantiateWasm?: (imports: WebAssembly.Imports,
                       successCallback: (
                           instance: WebAssembly.Instance,
                           module?: WebAssembly.Module) => void) =>
                       WebAssembly.Exports,
  } = {
    instantiateWasm:
        (imports: WebAssembly.Imports,
         successCallback:
             (instance: WebAssembly.Instance, module?: WebAssembly.Module) =>
                 void) => {
          const bytes = wasm;
          wasm = null;
          if (!bytes) {
            rejectInstantiate?.(
                new Error('Tenji WASM binary was already consumed.'));
            return {};
          }
          WebAssembly.instantiate(bytes, imports)
              .then(({instance, module}) => successCallback(instance, module))
              .catch((error) => rejectInstantiate?.(error));
          return {};
        },
  };
  try {
    const module = await Promise.race([
      loadTenjiWasm(moduleOptions as Parameters<Window['loadTenjiWasm']>[0]),
      instantiateError,
    ]);
    delete (module as {instantiateWasm?: unknown}).instantiateWasm;
    delete (module as {wasmBinary?: unknown}).wasmBinary;
    return module;
  } finally {
    wasm = null;
    rejectInstantiate = null;
    delete moduleOptions.instantiateWasm;
  }
}

async function handleInitMessage_(initMessage: InitMessage): Promise<void> {
  try {
    evalWrapperJs_(initMessage.tenjiData.wrapperJs);

    const loadTenjiWasm = (globalThis as any).loadTenjiWasm;
    if (typeof loadTenjiWasm !== 'function') {
      throw new Error(
          'Failed to load Tenji WASM module: loadTenjiWasm is unavailable.');
    }

    let wasm: ArrayBuffer|null = initMessage.tenjiData.wasm;
    // Drop references on the incoming message before async instantiation so
    // the transferred ArrayBuffers can be GC'd once WebAssembly consumes them.
    (initMessage as {tenjiData?: TenjiData}).tenjiData = undefined;

    try {
      const modulePromise = instantiateTenjiModule_(loadTenjiWasm, wasm);
      wasm = null;
      tenjiModule = await modulePromise;
    } catch (error) {
      throw new Error(
          'Failed to load Tenji WASM module: ' + errorToMessage(error));
    }
    postToParent(initResponse());
  } catch (error) {
    const errorMessage = errorToMessage(error);
    postToParent(initResponse(errorMessage));
  }
}

function handleTranslateMessage_(translateMessage: TranslateMessage): void {
  if (!tenjiModule) {
    console.error('Received translate request before Tenji module was loaded');
    postToParent(translateResponse(undefined, 'Tenji module not loaded'));
    return;
  }
  try {
    const text: string = translateMessage.text;

    // Step 1: Pre-compute boundaries for input text because Tenji deals in
    // UTF-8
    const inputBoundaries = StringUtil.buildUtf8OffsetTables(text);

    // Step 2: Initialize OffsetMap and seed it with the total number of UTF-8
    // input bytes
    const offsetMap = new tenjiModule.OffsetMap();
    // Emscripten instances must be explicitly freed to prevent memory leaks
    // in the sandbox
    let result: TranslateResult|null = null;
    try {
      offsetMap.Copy(inputBoundaries.totalBytes);

      // Step 3: Run translation while modifying the map in-place through the
      // bindings
      result = tenjiModule.ToTenjiWithOffsetMap(text, offsetMap);
      if (!result.ok) {
        throw new Error('Tenji translation failed');
      }

      // Step 4: Map the output cells to boundaries
      const outputBoundaries = StringUtil.buildUtf8OffsetTables(result.value);

      const textToBraille: number[] = [];
      const brailleToText: number[] = [];

      // Construct textToBraille (Length must equal text.length)
      for (let i = 0; i < text.length; i++) {
        // Find which UTF-8 byte this UTF-16 text index starts at:
        const srcByteIndex = inputBoundaries.utf16ToByte[i];
        // Consult map to find corresponding UTF-8 output byte
        const dstByteIndex = offsetMap.MapForward(srcByteIndex);
        // Find which UTF-16 JS index this mapped back to in output braille
        const brailleIndex = outputBoundaries.byteToUtf16[dstByteIndex];

        // Clamp to string length safeguard
        textToBraille.push(Math.min(brailleIndex, result.value.length));
      }

      // Construct brailleToText (Length must equal braille.length)
      // Since Tenji translation is monotonic, invert textToBraille directly.
      // This avoids OffsetMap.MapBack incorrectly mapping interior generated
      // bytes to the end of source spans. E.g., if textToBraille is [0, 2],
      // cells 0 and 1 belong to text 0, cell 2 belongs to text 1.
      let textIndex = 0;
      for (let brailleIndex = 0; brailleIndex < result.value.length;
           brailleIndex++) {
        // Advance textIndex if the NEXT text character starts at or before our
        // current braille cell.
        while (textIndex + 1 < text.length &&
               textToBraille[textIndex + 1] <= brailleIndex) {
          textIndex++;
        }
        brailleToText.push(textIndex);
      }

      postToParent(translateResponse(
          result.value, undefined, textToBraille, brailleToText));
    } finally {
      offsetMap.delete();
      result?.delete();
    }
  } catch (error) {
    const errorMessage = errorToMessage(error);
    postToParent(translateResponse(undefined, errorMessage));
  }
}

function handleBackTranslateMessage_(
    backTranslateMessage: BackTranslateMessage): void {
  if (!tenjiModule) {
    console.error(
        'Received backTranslate request before Tenji module was loaded');
    const response: BackTranslateResponse = {
      type: 'backTranslate',
      error: 'Tenji module not loaded',
    };
    postToParent(response);
    return;
  }
  try {
    const result =
        tenjiModule.TenjiToHiragana(backTranslateMessage.tenjiString);
    try {
      if (!result.ok) {
        throw new Error('Tenji back-translation failed');
      }
      const response:
          BackTranslateResponse = {type: 'backTranslate', value: result.value};
      postToParent(response);
    } finally {
      result.delete();
    }
  } catch (error) {
    const errorMessage = errorToMessage(error);
    const response:
        BackTranslateResponse = {type: 'backTranslate', error: errorMessage};
    postToParent(response);
  }
}

function handleConvertMessage_(convertMessage: ConvertMessage): void {
  if (!tenjiModule) {
    console.error('Received convert request before Tenji module was loaded');
    const response: ConvertResponse = {
      type: 'convert',
      error: 'Tenji module not loaded',
    };
    postToParent(response);
    return;
  }
  let result: EmbindStringVector|null = null;
  try {
    result = tenjiModule.MozcConvertHiraganaToKanji(
        convertMessage.reading, convertMessage.maxCandidates);
    const candidates: string[] = [];
    for (let i = 0; i < result.size(); i++) {
      candidates.push(result.get(i));
    }
    const response: ConvertResponse = {type: 'convert', candidates};
    postToParent(response);
  } catch (error) {
    const errorMessage = errorToMessage(error);
    const response: ConvertResponse = {type: 'convert', error: errorMessage};
    postToParent(response);
  } finally {
    // Emscripten instances must be explicitly freed to prevent memory leaks
    // in the sandbox.
    result?.delete();
  }
}

function handleMessage_(event: MessageEvent): void {
  if (!event.data) {
    return;
  }

  if (event.data.type === 'init') {
    void handleInitMessage_(event.data as InitMessage);
    return;
  }

  if (event.data.type === 'translate') {
    handleTranslateMessage_(event.data as TranslateMessage);
    return;
  }

  if (event.data.type === 'backTranslate') {
    handleBackTranslateMessage_(event.data as BackTranslateMessage);
    return;
  }

  if (event.data.type === 'convert') {
    handleConvertMessage_(event.data as ConvertMessage);
    return;
  }

  console.warn(
      'Unknown message type received in sandboxed wrapper: ' + event.data.type);
}

globalThis.addEventListener('message', handleMessage_);
// Notify the parent offscreen document once the message listener is registered.
// Guard against service worker imports where `window` is undefined (this file
// is also imported by tenji_translator.ts to expose TestImportManager exports).
if (typeof window !== 'undefined' && window.parent &&
    window.parent !== window) {
  postToParent({type: 'ready'});
}

TestImportManager.exportForTesting(
    [
      'setTenjiModuleForTesting',
      (m: TenjiModule|null) => {
        tenjiModule = m;
      }
    ],
    [
      'setPostToParentForTesting',
      (fn: ((msg: object) => void)|null) => {
        postToParent = fn ?? ((msg) => window.parent.postMessage(msg, '*'));
      }
    ],
    ['handleSandboxMessageForTesting', handleMessage_],
);
