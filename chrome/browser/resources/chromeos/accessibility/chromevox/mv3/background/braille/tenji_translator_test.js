// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

GEN_INCLUDE(['../../testing/chromevox_e2e_test_base.js']);

/** Returns a braille string built from cell bitmask values. */
function brailleString(...cells) {
  return cells.map(c => String.fromCharCode(BRAILLE_UNICODE_BLOCK_START + c))
      .join('');
}

/**
 * Returns a minimal wrapperJs source string defining globalThis.loadTenjiWasm
 * for testing the full SW -> Offscreen -> Sandboxed iframe pipeline without
 * requiring the real Tenji DLC WASM binary.
 */
function makeMockWrapperJs(expectedWasmByte) {
  return `
    globalThis.loadTenjiWasm = async (options) => {
      if ('wasmBinary' in options) {
        throw new Error('wasmBinary must not be passed to loadTenjiWasm');
      }
      if (typeof options.instantiateWasm !== 'function') {
        throw new Error('Expected options.instantiateWasm function');
      }
      const savedInstantiate = WebAssembly.instantiate;
      let bytes = null;
      WebAssembly.instantiate = async (buffer, _imports) => {
        bytes = new Uint8Array(buffer);
        return {instance: {}, module: {}};
      };
      try {
        await new Promise((resolve) => {
          options.instantiateWasm({}, (inst) => resolve(inst));
        });
      } finally {
        WebAssembly.instantiate = savedInstantiate;
      }
      if (!bytes || bytes.length === 0 || bytes[0] !== ${expectedWasmByte}) {
        throw new Error(
            'Unexpected WASM payload: ' + bytes?.length + ',' + bytes?.[0]);
      }
      class MockOffsetMap {
        Copy(_bytes) {}
        MapForward(byte) { return byte * 3; }
        MapBack(byte) { return Math.floor(byte / 3); }
        delete() {}
      }
      return Object.assign(options, {
        OffsetMap: MockOffsetMap,
        ToTenjiWithOffsetMap: (_text, _map) => ({
          ok: true,
          value: String.fromCharCode(0x2801, 0x2803),
          delete() {},
        }),
        TenjiToHiragana: (_tenji) => ({
          ok: true,
          value: 'あいう',
          delete() {},
        }),
        MozcConvertHiraganaToKanji: (reading, maxCandidates) => {
          const items = [reading + ':kanji', 'max:' + maxCandidates];
          return {
            size: () => items.length,
            get: (i) => items[i],
            delete() {},
          };
        },
      });
    };
  `;
}

ChromeVoxTenjiTranslatorTest = class extends ChromeVoxE2ETest {
  async setUpDeferred() {
    await super.setUpDeferred();
    this.translator_ = new TenjiTranslator();
    this.resetState_();
    this.savedInstallTenji_ = chrome.accessibilityPrivate.installTenji;
    this.savedTenjiStartWorker_ = OffscreenBridge.tenjiStartWorker;
    this.savedTenjiTranslate_ = OffscreenBridge.tenjiTranslate;
    this.savedTenjiBackTranslate_ = OffscreenBridge.tenjiBackTranslate;
  }

  tearDown() {
    chrome.accessibilityPrivate.installTenji = this.savedInstallTenji_;
    OffscreenBridge.tenjiStartWorker = this.savedTenjiStartWorker_;
    OffscreenBridge.tenjiTranslate = this.savedTenjiTranslate_;
    OffscreenBridge.tenjiBackTranslate = this.savedTenjiBackTranslate_;
    this.resetState_();
    super.tearDown();
  }

  resetState_() {
    TenjiTranslator['pendingRequest_'] = false;
    TenjiTranslator['requestQueue_'] = [];
    TenjiTranslator['initPromise_'] = null;
  }

  /** Bypasses initialization and marks the translator as ready. */
  setInitialized_() {
    TenjiTranslator['initPromise_'] = Promise.resolve();
    TenjiTranslator['pendingRequest_'] = false;
  }
};

AX_TEST_F('ChromeVoxTenjiTranslatorTest', 'TranslateBasic', async function() {
  this.setInitialized_();
  OffscreenBridge.tenjiTranslate = (_text) => Promise.resolve({
    value: brailleString(1, 3),
    textToBraille: [0, 1],
    brailleToText: [0, 1],
  });

  await new Promise((resolve) => {
    this.translator_.translate(
        'ab', [], (cells, textToBraille, brailleToText) => {
          const bytes = new Uint8Array(cells);
          assertEquals(2, bytes.length);
          assertEquals(1, bytes[0]);
          assertEquals(3, bytes[1]);
          assertEqualsJSON([0, 1], textToBraille);
          assertEqualsJSON([0, 1], brailleToText);
          resolve();
        });
  });
});

// Newlines (\n) are passed through by the Tenji library and must map to 0
// (empty braille cell) rather than producing a negative byte value.
AX_TEST_F(
    'ChromeVoxTenjiTranslatorTest', 'TranslateLfNewlineMapsToZero',
    async function() {
      this.setInitialized_();
      OffscreenBridge.tenjiTranslate = (_text) => Promise.resolve({
        value: brailleString(5) + '\n' + brailleString(7),
        textToBraille: [0, 1, 2],
        brailleToText: [0, 1, 2],
      });

      await new Promise((resolve) => {
        this.translator_.translate('a\nb', [], (cells, _ttb, _btt) => {
          const bytes = new Uint8Array(cells);
          assertEquals(3, bytes.length);
          assertEquals(5, bytes[0]);
          assertEquals(0, bytes[1]);
          assertEquals(7, bytes[2]);
          resolve();
        });
      });
    });

// Characters above U+28FF are also outside the Braille block and must map to 0
// rather than wrapping silently in Uint8Array.
AX_TEST_F(
    'ChromeVoxTenjiTranslatorTest', 'TranslateCharAboveBrailleBlockMapsToZero',
    async function() {
      this.setInitialized_();
      const aboveBlock = String.fromCharCode(0x2900);  // one past U+28FF
      OffscreenBridge.tenjiTranslate = (_text) => Promise.resolve({
        value: brailleString(1) + aboveBlock + brailleString(3),
        textToBraille: [0, 1, 2],
        brailleToText: [0, 1, 2],
      });

      await new Promise((resolve) => {
        this.translator_.translate('abc', [], (cells, _ttb, _btt) => {
          const bytes = new Uint8Array(cells);
          assertEquals(3, bytes.length);
          assertEquals(1, bytes[0]);
          assertEquals(0, bytes[1]);
          assertEquals(3, bytes[2]);
          resolve();
        });
      });
    });

// CRLF sequences (\r\n) are also passed through and both bytes must map to 0.
AX_TEST_F(
    'ChromeVoxTenjiTranslatorTest', 'TranslateCrlfNewlineMapsToZero',
    async function() {
      this.setInitialized_();
      OffscreenBridge.tenjiTranslate = (_text) => Promise.resolve({
        value: brailleString(2) + '\r\n' + brailleString(4),
        textToBraille: [0, 1, 2, 3],
        brailleToText: [0, 1, 2, 3],
      });

      await new Promise((resolve) => {
        this.translator_.translate('a\r\nb', [], (cells, _ttb, _btt) => {
          const bytes = new Uint8Array(cells);
          assertEquals(4, bytes.length);
          assertEquals(2, bytes[0]);
          assertEquals(0, bytes[1]);
          assertEquals(0, bytes[2]);
          assertEquals(4, bytes[3]);
          resolve();
        });
      });
    });

AX_TEST_F(
    'ChromeVoxTenjiTranslatorTest', 'TranslateNullResultReturnsEmpty',
    async function() {
      this.setInitialized_();
      OffscreenBridge.tenjiTranslate = (_text) => Promise.resolve(null);

      await new Promise((resolve) => {
        this.translator_.translate(
            'ab', [], (cells, textToBraille, brailleToText) => {
              assertEquals(0, cells.byteLength);
              assertEqualsJSON([], textToBraille);
              assertEqualsJSON([], brailleToText);
              resolve();
            });
      });
    });

AX_TEST_F(
    'ChromeVoxTenjiTranslatorTest', 'TranslateRejectionReturnsEmpty',
    async function() {
      this.setInitialized_();
      OffscreenBridge.tenjiTranslate = (_text) =>
          Promise.reject(new Error('translation failed'));

      await new Promise((resolve) => {
        this.translator_.translate(
            'ab', [], (cells, textToBraille, brailleToText) => {
              assertEquals(0, cells.byteLength);
              assertEqualsJSON([], textToBraille);
              assertEqualsJSON([], brailleToText);
              resolve();
            });
      });
    });

AX_TEST_F(
    'ChromeVoxTenjiTranslatorTest', 'BackTranslateBasic', async function() {
      this.setInitialized_();
      OffscreenBridge.tenjiBackTranslate = (_tenjiString) =>
          Promise.resolve('あいう');

      await new Promise((resolve) => {
        this.translator_.backTranslate(
            new Uint8Array([1, 3, 7]).buffer, (text) => {
              assertEquals('あいう', text);
              resolve();
            });
      });
    });

AX_TEST_F(
    'ChromeVoxTenjiTranslatorTest', 'BackTranslateNullResultReturnsNull',
    async function() {
      this.setInitialized_();
      OffscreenBridge.tenjiBackTranslate = (_tenjiString) =>
          Promise.resolve(null);

      await new Promise((resolve) => {
        this.translator_.backTranslate(new Uint8Array([1]).buffer, (text) => {
          assertEquals(null, text);
          resolve();
        });
      });
    });

AX_TEST_F(
    'ChromeVoxTenjiTranslatorTest', 'BackTranslateRejectionReturnsNull',
    async function() {
      this.setInitialized_();
      OffscreenBridge.tenjiBackTranslate = (_tenjiString) =>
          Promise.reject(new Error('back translation failed'));

      await new Promise((resolve) => {
        this.translator_.backTranslate(new Uint8Array([1]).buffer, (text) => {
          assertEquals(null, text);
          resolve();
        });
      });
    });

AX_TEST_F(
    'ChromeVoxTenjiTranslatorTest', 'BackTranslatePreInitReturnsNull',
    async function() {
      // initPromise_ is null (not initialized)
      await new Promise((resolve) => {
        this.translator_.backTranslate(
            new Uint8Array([1, 3]).buffer, (text) => {
              assertEquals(null, text);
              resolve();
            });
      });

      assertEquals(0, TenjiTranslator['requestQueue_'].length);
    });

AX_TEST_F(
    'ChromeVoxTenjiTranslatorTest', 'BackTranslateCellsConvertedToTenjiChars',
    async function() {
      this.setInitialized_();
      let capturedInput = null;
      OffscreenBridge.tenjiBackTranslate = (tenjiString) => {
        capturedInput = tenjiString;
        return Promise.resolve('か');
      };

      await new Promise((resolve) => {
        this.translator_.backTranslate(
            new Uint8Array([1, 0xFF]).buffer, (_text) => {
              resolve();
            });
      });

      // Each byte should be offset by BRAILLE_UNICODE_BLOCK_START.
      assertEquals(
          String.fromCharCode(BRAILLE_UNICODE_BLOCK_START + 1) +
              String.fromCharCode(BRAILLE_UNICODE_BLOCK_START + 0xFF),
          capturedInput);
    });

AX_TEST_F(
    'ChromeVoxTenjiTranslatorTest', 'PreInitRequestsReturnEmpty',
    async function() {
      let callbackCount = 0;
      const p1 = new Promise((resolve) => {
        this.translator_.translate(
            'a', [], (cells, textToBraille, brailleToText) => {
              assertEquals(0, cells.byteLength);
              assertEqualsJSON([], textToBraille);
              assertEqualsJSON([], brailleToText);
              callbackCount++;
              resolve();
            });
      });
      const p2 = new Promise((resolve) => {
        this.translator_.translate(
            'b', [], (cells, textToBraille, brailleToText) => {
              assertEquals(0, cells.byteLength);
              assertEqualsJSON([], textToBraille);
              assertEqualsJSON([], brailleToText);
              callbackCount++;
              resolve();
            });
      });

      await Promise.all([p1, p2]);
      assertEquals(2, callbackCount);
      assertEquals(0, TenjiTranslator['requestQueue_'].length);
    });

AX_TEST_F('ChromeVoxTenjiTranslatorTest', 'InitSuccess', async function() {
  const wrapperJs = new ArrayBuffer(8);
  const wasm = new ArrayBuffer(16);
  let receivedData = null;
  OffscreenBridge.tenjiStartWorker = (data) => {
    receivedData = data;
    return Promise.resolve();
  };
  chrome.accessibilityPrivate.installTenji = (callback) => {
    callback({wrapperJs, wasm});
  };

  assertEquals(null, TenjiTranslator['initPromise_']);
  assertTrue(await this.translator_.init());
  assertNotEquals(null, TenjiTranslator['initPromise_']);
  // Raw ArrayBuffers are passed directly without base64 encoding.
  assertTrue(receivedData.wrapperJs instanceof ArrayBuffer);
  assertTrue(receivedData.wasm instanceof ArrayBuffer);
  assertEquals(8, receivedData.wrapperJs.byteLength);
  assertEquals(16, receivedData.wasm.byteLength);
});

AX_TEST_F(
    'ChromeVoxTenjiTranslatorTest', 'InitNullDataReturnsFalse',
    async function() {
      let startWorkerCalled = false;
      OffscreenBridge.tenjiStartWorker = () => {
        startWorkerCalled = true;
        return Promise.resolve();
      };
      chrome.accessibilityPrivate.installTenji = (callback) => {
        callback(undefined);
      };

      assertFalse(await this.translator_.init());
      assertFalse(startWorkerCalled);
      assertEquals(null, TenjiTranslator['initPromise_']);
    });

AX_TEST_F(
    'ChromeVoxTenjiTranslatorTest', 'InitFailureFailsQueuedRequests',
    async function() {
      OffscreenBridge.tenjiStartWorker = () =>
          Promise.reject(new Error('start failed'));
      chrome.accessibilityPrivate.installTenji = (callback) => {
        callback({wrapperJs: new ArrayBuffer(8), wasm: new ArrayBuffer(8)});
      };

      let callbackCount = 0;
      const p1 = new Promise((resolve) => {
        this.translator_.translate('a', [], (cells) => {
          assertEquals(0, cells.byteLength);
          callbackCount++;
          resolve();
        });
      });

      assertFalse(await this.translator_.init());
      await p1;
      assertEquals(1, callbackCount);
    });

// Verifies OffscreenBridge.tenjiStartWorker rejects cleanly if no offscreen
// document context or matching client can be found.
AX_TEST_F(
    'ChromeVoxTenjiTranslatorTest', 'InitMissingOffscreenClientReturnsFalse',
    async function() {
      const savedGetContexts = chrome.runtime.getContexts.bind(chrome.runtime);
      const savedMatchAll = self.clients.matchAll.bind(self.clients);
      chrome.accessibilityPrivate.installTenji = (callback) => {
        callback({wrapperJs: new ArrayBuffer(8), wasm: new ArrayBuffer(8)});
      };

      try {
        chrome.runtime.getContexts = () => Promise.resolve([]);
        assertFalse(await this.translator_.init());
        assertEquals(null, TenjiTranslator['initPromise_']);

        chrome.runtime.getContexts = savedGetContexts;
        self.clients.matchAll = () => Promise.resolve([]);
        assertFalse(await this.translator_.init());
        assertEquals(null, TenjiTranslator['initPromise_']);
      } finally {
        chrome.runtime.getContexts = savedGetContexts;
        self.clients.matchAll = savedMatchAll;
      }
    });

// Verifies OffscreenBridge.tenjiStartWorker rejects cleanly rather than hanging
// if the offscreen document never replies with 'ready'.
AX_TEST_F(
    'ChromeVoxTenjiTranslatorTest', 'InitOffscreenReadyTimeoutReturnsFalse',
    async function() {
      const savedMatchAll = self.clients.matchAll.bind(self.clients);
      const savedReadyTimeout = OffscreenBridge['tenjiReadyTimeoutMs_'];
      const offscreenUrl =
          chrome.runtime.getURL('chromevox/mv3/offscreen/offscreen.html');
      let receivedPort = null;
      self.clients.matchAll = () => Promise.resolve([{
        url: offscreenUrl,
        postMessage: (_msg, transfer) => {
          receivedPort = transfer[0];
        },
      }]);
      OffscreenBridge['tenjiReadyTimeoutMs_'] = 50;
      const wrapperJs = new ArrayBuffer(8);
      const wasm = new ArrayBuffer(8);
      chrome.accessibilityPrivate.installTenji = (callback) => {
        callback({wrapperJs, wasm});
      };

      try {
        assertFalse(await this.translator_.init());
        assertEquals(null, TenjiTranslator['initPromise_']);
        // Buffers should not be transferred before 'ready' is received.
        assertEquals(8, wrapperJs.byteLength);
        assertEquals(8, wasm.byteLength);
      } finally {
        receivedPort?.close();
        OffscreenBridge['tenjiReadyTimeoutMs_'] = savedReadyTimeout;
        self.clients.matchAll = savedMatchAll;
      }
    });

// Verifies OffscreenBridge.tenjiStartWorker rejects cleanly rather than hanging
// if the offscreen document replies with 'ready' but never finishes startup.
AX_TEST_F(
    'ChromeVoxTenjiTranslatorTest', 'InitOffscreenStartTimeoutReturnsFalse',
    async function() {
      const savedMatchAll = self.clients.matchAll.bind(self.clients);
      const savedStartTimeout = OffscreenBridge['tenjiStartTimeoutMs_'];
      const offscreenUrl =
          chrome.runtime.getURL('chromevox/mv3/offscreen/offscreen.html');
      let receivedPort = null;
      self.clients.matchAll = () => Promise.resolve([{
        url: offscreenUrl,
        postMessage: (_msg, transfer) => {
          receivedPort = transfer[0];
          receivedPort.postMessage({type: 'ready'});
        },
      }]);
      OffscreenBridge['tenjiStartTimeoutMs_'] = 50;
      const wrapperJs = new ArrayBuffer(8);
      const wasm = new ArrayBuffer(8);
      chrome.accessibilityPrivate.installTenji = (callback) => {
        callback({wrapperJs, wasm});
      };

      try {
        assertFalse(await this.translator_.init());
        assertEquals(null, TenjiTranslator['initPromise_']);
        // Buffers were transferred after 'ready' was received.
        assertEquals(0, wrapperJs.byteLength);
        assertEquals(0, wasm.byteLength);
      } finally {
        receivedPort?.close();
        OffscreenBridge['tenjiStartTimeoutMs_'] = savedStartTimeout;
        self.clients.matchAll = savedMatchAll;
      }
    });

// Exercises the real OffscreenBridge.tenjiStartWorker -> TenjiWorker ->
// sandboxed_tenji_wrapper.html pipeline (MessageChannel ArrayBuffer transfer,
// sandbox readiness handshake, and translate/backTranslate/convert calls).
AX_TEST_F(
    'ChromeVoxTenjiTranslatorTest', 'OffscreenBridgeStartWorkerEndToEnd',
    async function() {
      const wrapperJs =
          new TextEncoder().encode(makeMockWrapperJs(0x42)).buffer;
      const wasm = new Uint8Array([0x42, 1, 2, 3]).buffer;
      chrome.accessibilityPrivate.installTenji = (callback) => {
        callback({wrapperJs, wasm});
      };

      assertTrue(await this.translator_.init());
      // Buffers must be transferred (detached in the service worker).
      assertEquals(0, wrapperJs.byteLength);
      assertEquals(0, wasm.byteLength);

      await new Promise((resolve) => {
        this.translator_.translate(
            'ab', [], (cells, textToBraille, brailleToText) => {
              const bytes = new Uint8Array(cells);
              assertEquals(2, bytes.length);
              assertEquals(1, bytes[0]);
              assertEquals(3, bytes[1]);
              assertEqualsJSON([0, 1], textToBraille);
              assertEqualsJSON([0, 1], brailleToText);
              resolve();
            });
      });

      await new Promise((resolve) => {
        this.translator_.backTranslate(
            new Uint8Array([1, 3]).buffer, (text) => {
              assertEquals('あいう', text);
              resolve();
            });
      });

      const candidates = await OffscreenBridge.tenjiConvert('てんじ', 5);
      assertEqualsJSON(['てんじ:kanji', 'max:5'], candidates);

      // Calling tenjiStartWorker again once started should resolve immediately.
      await OffscreenBridge.tenjiStartWorker({
        wrapperJs: new ArrayBuffer(4),
        wasm: new ArrayBuffer(4),
      });
    });

// Verifies that initialization failures inside sandboxed_tenji_wrapper.html
// (both wrapper eval failure and WebAssembly.instantiate failure via
// instantiateWasm) reject OffscreenBridge.tenjiStartWorker cleanly (resetting
// TenjiTranslator state) and that a subsequent retry cleanly reloads the
// sandbox iframe.
AX_TEST_F(
    'ChromeVoxTenjiTranslatorTest', 'OffscreenBridgeStartWorkerErrorAndRetry',
    async function() {
      let attempt = 0;
      chrome.accessibilityPrivate.installTenji = (callback) => {
        attempt++;
        if (attempt === 1) {
          const badWrapper =
              new TextEncoder()
                  .encode('throw new Error("simulated wrapper failure");')
                  .buffer;
          callback({wrapperJs: badWrapper, wasm: new Uint8Array([0]).buffer});
        } else if (attempt === 2) {
          // Simulates an Emscripten wrapper calling Module.instantiateWasm with
          // invalid WASM bytes: WebAssembly.instantiate rejects and must not
          // hang loadTenjiWasm().
          const instantiateWrapper = new TextEncoder()
                                         .encode(`
            globalThis.loadTenjiWasm = (options) => new Promise((resolve) => {
              options.instantiateWasm({}, (inst) => resolve(inst));
            });
          `).buffer;
          callback({
            wrapperJs: instantiateWrapper,
            wasm: new Uint8Array([0x00, 0x01, 0x02, 0x03]).buffer,
          });
        } else {
          const goodWrapper =
              new TextEncoder().encode(makeMockWrapperJs(0x77)).buffer;
          callback(
              {wrapperJs: goodWrapper, wasm: new Uint8Array([0x77]).buffer});
        }
      };

      // First attempt fails during wrapperJs eval and propagates to SW.
      assertFalse(await this.translator_.init());
      assertEquals(null, TenjiTranslator['initPromise_']);

      // Second attempt fails during WebAssembly.instantiate and propagates.
      assertFalse(await this.translator_.init());
      assertEquals(null, TenjiTranslator['initPromise_']);

      // Third attempt reloads a fresh sandbox iframe, waits for 'ready', and
      // succeeds.
      assertTrue(await this.translator_.init());
      assertEquals(3, attempt);

      await new Promise((resolve) => {
        this.translator_.translate('ab', [], (cells) => {
          const bytes = new Uint8Array(cells);
          assertEquals(2, bytes.length);
          assertEquals(1, bytes[0]);
          assertEquals(3, bytes[1]);
          resolve();
        });
      });
    });

// Verifies that after initialization completes, neither tenjiModule/options
// nor a captured instantiateWasm callback retains the raw WASM ArrayBuffer.
AX_TEST_F(
    'ChromeVoxTenjiTranslatorTest',
    'OffscreenBridgeStartWorkerReleasesWasmBuffers', async function() {
      const wrapperJs = new TextEncoder()
                            .encode(`
        globalThis.loadTenjiWasm = async (options) => {
          if ('wasmBinary' in options) {
            throw new Error('wasmBinary must not be passed to loadTenjiWasm');
          }
          const capturedInstantiateWasm = options.instantiateWasm;
          const savedInstantiate = WebAssembly.instantiate;
          let instantiateCalls = 0;
          WebAssembly.instantiate = async (buffer, _imports) => {
            instantiateCalls++;
            const bytes = new Uint8Array(buffer);
            if (bytes.length !== 4 || bytes[0] !== 0x5A) {
              throw new Error('Unexpected WASM payload');
            }
            return {instance: {}, module: {}};
          };
          try {
            await new Promise((resolve) => {
              capturedInstantiateWasm({}, (inst) => resolve(inst));
            });
          } finally {
            WebAssembly.instantiate = savedInstantiate;
          }
          class MockOffsetMap {
            Copy(_bytes) {}
            MapForward(byte) { return byte * 3; }
            MapBack(byte) { return Math.floor(byte / 3); }
            delete() {}
          }
          // Return options itself, mirroring Emscripten's Module = moduleArg.
          return Object.assign(options, {
            OffsetMap: MockOffsetMap,
            ToTenjiWithOffsetMap: (_text, _map) => {
              if ('wasmBinary' in options || 'instantiateWasm' in options) {
                throw new Error(
                    'tenjiModule retained wasmBinary or instantiateWasm');
              }
              // Re-calling the captured callback must not see any ArrayBuffer.
              let secondCallSawBuffer = false;
              const origInstantiate = WebAssembly.instantiate;
              WebAssembly.instantiate = async () => {
                secondCallSawBuffer = true;
                return {instance: {}, module: {}};
              };
              try {
                capturedInstantiateWasm({}, () => {});
              } finally {
                WebAssembly.instantiate = origInstantiate;
              }
              if (instantiateCalls !== 1 || secondCallSawBuffer) {
                throw new Error('Captured instantiateWasm still held buffer');
              }
              return {
                ok: true,
                value: String.fromCharCode(0x2801, 0x2803),
                delete() {},
              };
            },
          });
        };
      `).buffer;
      const wasm = new Uint8Array([0x5A, 1, 2, 3]).buffer;
      chrome.accessibilityPrivate.installTenji = (callback) => {
        callback({wrapperJs, wasm});
      };

      assertTrue(await this.translator_.init());
      assertEquals(0, wrapperJs.byteLength);
      assertEquals(0, wasm.byteLength);

      await new Promise((resolve) => {
        this.translator_.translate('ab', [], (cells) => {
          const bytes = new Uint8Array(cells);
          assertEquals(2, bytes.length);
          assertEquals(1, bytes[0]);
          assertEquals(3, bytes[1]);
          resolve();
        });
      });
    });
