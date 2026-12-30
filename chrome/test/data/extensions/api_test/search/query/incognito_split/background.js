// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

const assertEq = chrome.test.assertEq;
const assertLastError = chrome.test.assertLastError;
const assertNoLastError = chrome.test.assertNoLastError;
const assertTrue = chrome.test.assertTrue;
const succeed = chrome.test.succeed;

const SEARCH_WORDS = 'search words';

// This is a split mode extension, but we only care about running the
// incognito portion.
if (chrome.extension.inIncognitoContext) {
  chrome.test.runTests([

    // Verify search results shown in specified incognito tab.
    function IncognitoSpecificTab() {
      chrome.tabs.query({active: true, currentWindow: true}, (tabs) => {
        testHelper(tabs, {text: SEARCH_WORDS, tabId: tabs[0].id});
      });
    },

    // Verify search results shown in current incognito tab.
    function IncognitoNoDisposition() {
      chrome.tabs.query({active: true, currentWindow: true}, (tabs) => {
        testHelper(tabs, {text: SEARCH_WORDS});
      });
    },
  ]);
}

const testHelper = (tabs, queryInfo) => {
  assertEq(1, tabs.length);
  const tab = tabs[0];
  // The browser test should have spun up an incognito browser, which
  // should be active.
  assertTrue(tab.incognito);
  // The C++ test passes the default search engine's host.
  chrome.test.getConfig((config) => {
    addTabListener(tab.id, config.customArg);
    chrome.search.query(queryInfo, () => {
      assertNoLastError();
      chrome.tabs.query({windowId: tab.windowId}, (tabs) => {});
    });
  });
};

const addTabListener = (tabIdExpected, expectedHostname) => {
  chrome.tabs.onUpdated.addListener(function listener(tabId, changeInfo, tab) {
    if (tabId !== tabIdExpected || changeInfo.status !== 'complete') {
      return;  // Not our tab.
    }
    // Note: make sure to stop listening to future events, so that this
    // doesn't affect future tests.
    chrome.tabs.onUpdated.removeListener(listener);
    // The tab finished loading. It should be on the default search engine.
    const hostname = new URL(tab.url).hostname;
    assertEq(expectedHostname, hostname);
    succeed();
  });
};
