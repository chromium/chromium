// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome/browser/resources/history/history.js';

import type {HistoryAppElement} from 'chrome/browser/resources/history/history.js';
import {BrowserProxyImpl} from 'chrome/browser/resources/history/history.js';
import {assertEquals} from 'chrome/test/data/webui/chai_assert.js';
import {TestHistoryBrowserProxy} from 'chrome/test/data/webui/history/test_browser_proxy.js';
import {createHistoryInfo} from 'chrome/test/data/webui/history/test_util.js';
import {microtasksFinished} from 'chrome/test/data/webui/test_util.js';

suite('routing-with-query-param', function() {
  let app: HistoryAppElement;
  let expectedQuery: string;
  let testProxy: TestHistoryBrowserProxy;

  setup(function() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    window.history.replaceState({}, '', '/?q=query');
    testProxy = new TestHistoryBrowserProxy();
    BrowserProxyImpl.setInstance(testProxy);

    testProxy.handler.setResultFor('queryHistory', Promise.resolve({
      results: {
        info: createHistoryInfo('query'),
        value: [],
      },
    }));

    app = document.createElement('history-app');
    document.body.appendChild(app);
    expectedQuery = 'query';
  });

  test('search initiated on load', async function() {
    const query = await testProxy.handler.whenCalled('queryHistory');
    assertEquals(expectedQuery, query[0]);
    await microtasksFinished();
    assertEquals(
        expectedQuery, app.$.toolbar.$.mainToolbar.getSearchField().getValue());
  });
});
