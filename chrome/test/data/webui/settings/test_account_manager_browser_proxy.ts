// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {Account, AccountManagerBrowserProxy} from 'chrome://settings/settings.js';
import {TestBrowserProxy} from 'chrome://webui-test/test_browser_proxy.js';

export class TestAccountManagerBrowserProxy extends TestBrowserProxy implements
    AccountManagerBrowserProxy {
  private accounts_: Account[] = [{
    id: '123',
    accountType: 1,
    isDeviceAccount: true,
    isSignedIn: true,
    unmigrated: false,
    fullName: 'Primary Account',
    email: 'primary@example.com',
    pic: 'data:image/png;base64,primaryAccountPicData',
  }];

  constructor() {
    super(['getAccounts']);
  }

  setAccounts(accounts: Account[]) {
    this.accounts_ = accounts;
  }

  getAccounts(): Promise<Account[]> {
    this.methodCalled('getAccounts');
    return Promise.resolve(this.accounts_);
  }
}
