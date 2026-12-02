// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

/**
 * @fileoverview Self-contained Liblouis WebAssembly worker wrapper.
 * Receives JSON-RPC messages from ChromeVox and translates braille via
 * Liblouis WebAssembly exports.
 */

'use strict';

/**
 * A lightweight memory pool tracking allocations in Wasm linear memory.
 */
class WasmMemPool {
  /**
   * @param {!WebAssembly.Instance} instance
   */
  constructor(instance) {
    this.exports_ = instance.exports;
    this.ptrs_ = [];
    this.encoder_ = new TextEncoder();
  }

  /**
   * Allocates |bytes| in Wasm memory and records the pointer for cleanup.
   * @param {number} bytes
   * @return {number} Pointer in Wasm memory.
   */
  malloc(bytes) {
    const ptr = this.exports_.malloc(bytes);
    if (!ptr) {
      throw new Error(`Wasm malloc failed for ${bytes} bytes.`);
    }
    this.ptrs_.push(ptr);
    return ptr;
  }

  /**
   * Copies a null-terminated UTF-8 string into Wasm memory.
   * @param {string} str
   * @return {number} Pointer in Wasm memory.
   */
  allocateString(str) {
    const encoded = this.encoder_.encode(str);
    const ptr = this.malloc(encoded.length + 1);
    const u8 =
        new Uint8Array(this.exports_.memory.buffer, ptr, encoded.length + 1);
    u8.set(encoded);
    u8[encoded.length] = 0;
    return ptr;
  }

  /**
   * Frees all allocations tracked by this pool.
   */
  freeAll() {
    for (let i = 0; i < this.ptrs_.length; i++) {
      this.exports_.free(this.ptrs_[i]);
    }
    this.ptrs_ = [];
  }
}

class LiblouisWrapper {
  constructor() {
    this.exports_ = null;
    this.pool_ = null;

    if (typeof self !== 'undefined' &&
        typeof self.addEventListener === 'function') {
      self.addEventListener('message', (message) => {
        let command;
        try {
          command = JSON.parse(message.data);
        } catch (e) {
          console.error('Invalid JSON message to LiblouisWrapper:', e);
          return;
        }

        switch (command.command) {
          case 'load':
            this.initWasm(command);
            break;
          case 'CheckTable':
            this.checkTable(command);
            break;
          case 'Translate':
            this.translate(command);
            break;
          case 'BackTranslate':
            this.backTranslate(command);
            break;
          default:
            console.error('Unknown Liblouis command:', command.command);
            break;
        }
      });
    }
  }

  /**
   * Returns a fresh DataView over Wasm memory (handles memory growth).
   * @return {!DataView}
   */
  getView_() {
    return new DataView(this.exports_.memory.buffer);
  }

  /**
   * Asynchronously loads the WebAssembly module and bundled tables archive.
   * @param {!Object} command
   */
  async initWasm(command) {
    try {
      const [wasmResp, dataResp] = await Promise.all([
        fetch('liblouis_wasm.wasm'),
        fetch('liblouis_wasm.data'),
      ]);
      if (!wasmResp.ok) {
        throw new Error(
            `Failed to fetch liblouis_wasm.wasm: ${wasmResp.status}`);
      }
      if (!dataResp.ok) {
        throw new Error(
            `Failed to fetch liblouis_wasm.data: ${dataResp.status}`);
      }
      const [wasmBytes, dataBuf] = await Promise.all([
        wasmResp.arrayBuffer(),
        dataResp.arrayBuffer(),
      ]);
      const dataBytes = new Uint8Array(dataBuf);

      const res = await WebAssembly.instantiate(wasmBytes, {});
      this.exports_ = res.instance.exports;
      this.pool_ = new WasmMemPool(res.instance);

      // Load pre-packaged tables archive into Wasm memory.
      const dataPtr = this.exports_.malloc(dataBytes.length);
      if (!dataPtr) {
        throw new Error(
            `Wasm malloc failed for tables archive (${dataBytes.length} bytes).`);
      }
      new Uint8Array(this.exports_.memory.buffer, dataPtr, dataBytes.length)
          .set(dataBytes);
      const loadedTables =
          this.exports_.load_tables_archive(dataPtr, dataBytes.length);
      if (loadedTables <= 0) {
        throw new Error('Failed to load liblouis tables archive.');
      }

      const reply = {
        loaded: true,
        success: true,
        in_reply_to: command['message_id'],
      };
      self.postMessage(JSON.stringify(reply));
    } catch (e) {
      this.exports_ = null;
      this.pool_ = null;
      console.error('Failed to initialize Liblouis WebAssembly:', e);
      const reply = {
        loaded: false,
        success: false,
        error: e.toString(),
        in_reply_to: command['message_id'],
      };
      self.postMessage(JSON.stringify(reply));
    }
  }

  /**
   * Verifies table availability and validity.
   * @param {!Object} command
   */
  checkTable(command) {
    const messageId = command['message_id'];
    if (!this.exports_) {
      self.postMessage(JSON.stringify({
        in_reply_to: messageId,
        success: false,
      }));
      return;
    }

    let msg;
    try {
      this.exports_.lou_free();

      const tableNames = command['table_names'];
      const tableNamesPtr = this.pool_.allocateString(tableNames);
      const tableCount = this.exports_.lou_checkTable(tableNamesPtr);
      msg = {
        in_reply_to: messageId,
        success: tableCount > 0,
      };
    } catch (e) {
      console.error('Liblouis CheckTable error:', e);
      msg = {
        in_reply_to: messageId,
        success: false,
        error: e.toString(),
      };
    } finally {
      this.pool_.freeAll();
    }
    self.postMessage(JSON.stringify(msg));
  }

  /**
   * Handles forward translation requests.
   * @param {!Object} command
   */
  translate(command) {
    this.translateOrBackTranslate_(
        command['table_names'], command['text'], command['message_id'],
        command['form_type_map']);
  }

  /**
   * Handles back-translation requests.
   * @param {!Object} command
   */
  backTranslate(command) {
    this.translateOrBackTranslate_(
        command['table_names'], command['cells'], command['message_id'],
        /*formTypeMap=*/ null, /*backTranslate=*/ true);
  }

  /**
   * Performs forward translation or back-translation.
   * @private
   */
  translateOrBackTranslate_(
      tableNames, contents, messageId, formTypeMap, backTranslate) {
    if (!this.exports_) {
      self.postMessage(JSON.stringify({
        in_reply_to: messageId,
        success: false,
      }));
      return;
    }

    let msg = null;
    try {
      const tableNamesPtr = this.pool_.allocateString(tableNames);

      // The backtranslated string is encoded as 2-hex characters per byte.
      // The forward translated string is an ordinary JS string.
      const inLen =
          backTranslate ? (contents.length / 2 + 1) : (contents.length + 1);
      const inBufPtr = this.pool_.malloc(inLen * 2);

      if (backTranslate) {
        if (contents.length % 2 !== 0) {
          throw new Error('Expected contents to be of even length.');
        }
        const view = this.getView_();
        for (let i = 0; i < contents.length; i += 2) {
          let twoBytes = 0x8000;
          twoBytes |= parseInt(contents[i], 16) << 4;
          twoBytes |= parseInt(contents[i + 1], 16);
          view.setInt16(inBufPtr + i, twoBytes, true);
        }
      } else {
        const view = this.getView_();
        for (let i = 0; i < contents.length; i++) {
          view.setUint16(inBufPtr + i * 2, contents.charCodeAt(i), true);
        }
      }
      // Null terminator.
      this.getView_().setInt16(inBufPtr + (inLen - 1) * 2, 0, true);

      const inLenPtr = this.pool_.malloc(4);
      let outLen = inLen;
      const maxAlloc = (inLen + 1) * 8;

      while (outLen < maxAlloc) {
        this.getView_().setInt32(inLenPtr, inLen, true);

        const outBufPtr = this.pool_.malloc(outLen * 2);
        const outLenPtr = this.pool_.malloc(4);
        this.getView_().setInt32(outLenPtr, outLen, true);

        let formTypeMapPtr = 0;
        if (!backTranslate && formTypeMap && formTypeMap.length > 0) {
          const typeformLen = Math.max(inLen, outLen);
          formTypeMapPtr = this.pool_.malloc(typeformLen * 2);
          const view = this.getView_();
          const copyLen = Math.min(formTypeMap.length, inLen - 1);
          for (let i = 0; i < copyLen; i++) {
            view.setUint16(formTypeMapPtr + i * 2, formTypeMap[i], true);
          }
          for (let i = copyLen; i < typeformLen; i++) {
            view.setUint16(formTypeMapPtr + i * 2, 0, true);
          }
        }

        let brailleToTextPtr = 0;
        let textToBraillePtr = 0;
        let ok = 0;
        if (backTranslate) {
          ok = this.exports_.lou_backTranslateString(
              tableNamesPtr, inBufPtr, inLenPtr, outBufPtr, outLenPtr,
              /*typeform=*/ 0, /*spacing=*/ 0, /*mode=*/ 4 /* dots */);
        } else {
          brailleToTextPtr = this.pool_.malloc(outLen * 4);
          textToBraillePtr = this.pool_.malloc(outLen * 4);
          ok = this.exports_.lou_translate(
              tableNamesPtr, inBufPtr, inLenPtr, outBufPtr, outLenPtr,
              formTypeMapPtr, /*spacing=*/ 0, textToBraillePtr,
              brailleToTextPtr, /*cursorPos=*/ 0, /*mode=*/ 4 /* dots */);
        }
        if (!ok) {
          break;
        }

        const view = this.getView_();
        const actualInLen = view.getInt32(inLenPtr, true);
        const actualOutLen = view.getInt32(outLenPtr, true);

        if ((inLen - 1) <= actualInLen && actualOutLen > 0) {
          msg = {in_reply_to: messageId, success: true};
          if (backTranslate) {
            let outBuf = '';
            for (let i = 0; i < actualOutLen; i++) {
              outBuf +=
                  String.fromCharCode(view.getUint16(outBufPtr + i * 2, true));
            }
            msg['text'] = outBuf;
          } else {
            msg['cells'] = this.getHexEncoding_(outBufPtr, actualOutLen);
            msg['text_to_braille'] =
                this.getIntArray_(textToBraillePtr, actualInLen);
            msg['braille_to_text'] =
                this.getIntArray_(brailleToTextPtr, actualOutLen);
          }

          // Regression workaround for Liblouis empty translation.
          if (backTranslate || actualInLen !== 1 || actualOutLen !== 1 ||
              msg['cells'] !== '00') {
            break;
          }
        }

        outLen *= 2;
      }
    } catch (e) {
      console.error('Liblouis translation error:', e);
      msg = {in_reply_to: messageId, success: false, error: e.toString()};
    } finally {
      this.pool_.freeAll();
    }

    self.postMessage(
        JSON.stringify(msg || {in_reply_to: messageId, success: false}));
  }

  /**
   * Encodes 16-bit widechar cell buffer into 2-digit hex string per cell.
   * @private
   */
  getHexEncoding_(bufPtr, len) {
    const view = this.getView_();
    let ret = '';
    for (let i = 0; i < len; i++) {
      const byte = view.getUint16(bufPtr + i * 2, true) & 0x00ff;
      ret += LiblouisWrapper.BYTE_TO_HEX[byte >> 4];
      ret += LiblouisWrapper.BYTE_TO_HEX[byte & 0x0f];
    }
    return ret;
  }

  /**
   * Reads an int32 array from Wasm memory.
   * @private
   */
  getIntArray_(ptr, len) {
    const view = this.getView_();
    const ret = [];
    for (let i = 0; i < len; i++) {
      ret.push(view.getInt32(ptr + i * 4, true));
    }
    return ret;
  }
}

LiblouisWrapper.BYTE_TO_HEX = '0123456789abcdef';

new LiblouisWrapper();
