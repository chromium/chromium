// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {PdfViewerElement} from 'chrome-extension://mhjfbmdgcfjbbpaeojofohoefgiehjai/pdf_viewer_wrapper.js';
import {PluginController} from 'chrome-extension://mhjfbmdgcfjbbpaeojofohoefgiehjai/pdf_viewer_wrapper.js';
import {eventToPromise, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {createMockPdfPluginForTest} from './test_util.js';

const viewer = document.body.querySelector<PdfViewerElement>('#viewer')!;

const tests = [
  async function testNoToken() {
    const whenConnectionDenied =
        eventToPromise('connection-denied-for-testing', viewer);
    window.postMessage({type: 'connect'});
    await whenConnectionDenied;
    chrome.test.succeed();
  },
  async function testBadToken() {
    const whenConnectionDenied =
        eventToPromise('connection-denied-for-testing', viewer);
    window.postMessage({type: 'connect', token: 'foo'});
    await whenConnectionDenied;
    chrome.test.succeed();
  },
  async function testOriginAndEmbedderRestrictions() {
    const port = new MessageChannel().port1;
    port.postMessage = () => chrome.test.fail('Unexpected reply');
    chrome.test.assertFalse(
        viewer.handleScriptingMessage(new MessageEvent('message', {
          data: {type: 'print'},
          source: port,
          origin: 'https://example.com',
        })));

    // `window.parent` (the PDF embedder host) is allowed to trigger 'print'
    // even with an opaque origin (e.g. file: or data: PDFs invoking
    // `window.print()`), but not 'selectAll'.
    const mockPlugin = createMockPdfPluginForTest();
    PluginController.getInstance().setPluginForTesting(mockPlugin);
    chrome.test.assertFalse(
        viewer.handleScriptingMessage(new MessageEvent('message', {
          data: {type: 'selectAll'},
          source: window.parent,
          origin: 'null',
        })));
    chrome.test.assertTrue(
        viewer.handleScriptingMessage(new MessageEvent('message', {
          data: {type: 'print'},
          source: window.parent,
          origin: 'null',
        })));
    await microtasksFinished();

    chrome.test.assertEq(
        1, mockPlugin.messages.filter(m => m.type === 'print').length);
    chrome.test.succeed();
  },
];

chrome.test.runTests(tests);
