// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {ClusterAction, MetricsProxy, RelatedSearchAction, VisitAction, VisitType} from 'chrome/browser/resources/history/history.js';
import {TestBrowserProxy as BaseTestBrowserProxy} from 'chrome/test/data/webui/test_browser_proxy.js';



export class TestMetricsProxy extends BaseTestBrowserProxy implements
    MetricsProxy {
  constructor() {
    super([
      'recordClusterAction',
      'recordRelatedSearchAction',
      'recordToggledVisibility',
      'recordVisitAction',
    ]);
  }

  recordClusterAction(action: ClusterAction, index: number) {
    this.methodCalled('recordClusterAction', [action, index]);
  }

  recordRelatedSearchAction(action: RelatedSearchAction, index: number) {
    this.methodCalled('recordRelatedSearchAction', [action, index]);
  }

  recordToggledVisibility(visible: boolean) {
    this.methodCalled('recordToggledVisibility', visible);
  }

  recordVisitAction(action: VisitAction, index: number, type: VisitType) {
    this.methodCalled('recordVisitAction', [action, index, type]);
  }
}
