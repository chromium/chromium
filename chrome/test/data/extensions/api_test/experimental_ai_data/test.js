// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

chrome.test.getConfig(config => {
  const {tabId, expectedError} = JSON.parse(config.customArg);

  // APC debugging helpers belong in chrome.apcPrivate, not experimentalAiData.
  chrome.test.assertEq(undefined, chrome.apcPrivate);
  chrome.test.assertEq(undefined, chrome.experimentalAiData.getApcSnapshot);
  chrome.test.assertEq(undefined, chrome.experimentalAiData.getDomNodeId);
  chrome.test.assertEq(
      undefined, chrome.experimentalAiData.getNodeForDomNodeId);
  chrome.test.assertEq('function', typeof chrome.experimentalAiData.getAiData);
  chrome.test.assertEq(
      'function', typeof chrome.experimentalAiData.getAiDataWithSpecifier);
  chrome.test.assertEq(
      'function', typeof chrome.experimentalAiData.getTextSurroundingSelection);

  if (expectedError) {
    chrome.test.runTests([
      async function rejectsUnauthorizedCalls() {
        await chrome.test.assertPromiseRejects(
            chrome.experimentalAiData.getAiData(0, '', '', tabId),
            `Error: ${expectedError}`);
        await chrome.test.assertPromiseRejects(
            chrome.experimentalAiData.getAiDataWithSpecifier(
                tabId, new ArrayBuffer(0)),
            `Error: ${expectedError}`);
        await chrome.test.assertPromiseRejects(
            chrome.experimentalAiData.getTextSurroundingSelection(tabId, 8),
            `Error: ${expectedError}`);
        chrome.test.succeed();
      },
    ]);
    return;
  }

  chrome.test.runTests([
    async function getsTextSurroundingSelection() {
      await chrome.scripting.executeScript({
        target: {tabId},
        func: () => {
          const textNode = document.body.firstChild;
          const range = document.createRange();
          range.setStart(textNode, 4);
          range.setEnd(textNode, 12);
          const selection = window.getSelection();
          selection.removeAllRanges();
          selection.addRange(range);
        },
      });
      const result =
          await chrome.experimentalAiData.getTextSurroundingSelection(tabId, 8);
      chrome.test.assertEq('APC snapshot bro', result.content);
      chrome.test.assertEq(4, result.startOffset);
      chrome.test.assertEq(12, result.endOffset);
      chrome.test.succeed();
    },
  ]);
});
