// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

let targetTabId;

function runExecuteScript() {
  chrome.test.runTests([
    function passUserGestureToExecutedScript() {
      chrome.runtime.onMessage.addListener(
          chrome.test.callbackPass(function(request, sender, sendResponse) {
            // The script executed by executeScript should run in a
            // user gesture context.
            chrome.test.assertTrue(request.user_gesture);
          }),
      );
      const code = 'chrome.runtime.sendMessage({' +
          '    user_gesture: chrome.test.isProcessingUserGesture()});';
      chrome.tabs.executeScript(targetTabId, {code: code});
    },
  ]);
}

chrome.test.getConfig(function(config) {
  const relativePath = '/extensions/api_test/executescript/run_at/test.html';
  const testUrl = `http://b.com:${config.testServer.port}${relativePath}`;
  chrome.tabs.onUpdated.addListener(function onUpdated(tabId, changeInfo, tab) {
    if (changeInfo.status !== 'complete') {
      return;
    }
    chrome.tabs.onUpdated.removeListener(onUpdated);
    targetTabId = tabId;
    chrome.test.sendMessage('ready', function(reply) {
      if (reply === 'wait') {
        return;
      }
      chrome.test.runWithUserGesture(runExecuteScript);
    });
  });
  chrome.tabs.create({url: testUrl});
});
