// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {ChromeSigninAccessPoint, ChromeSigninUserChoiceInfo, StoredAccount, SyncBrowserProxy, SyncPrefs, SyncStatus, UserSelectableType} from 'chrome://os-settings/os_settings.js';
import {ChromeSigninUserChoice, PageStatus, SignedInState, StatusAction} from 'chrome://os-settings/os_settings.js';
import {TestBrowserProxy} from 'chrome://webui-test/test_browser_proxy.js';

export class TestSyncBrowserProxy extends TestBrowserProxy implements
    SyncBrowserProxy {
  private storedAccounts_: StoredAccount[] = [];
  private profileAvatarURL_: string = '';
  private syncStatus_: SyncStatus = {
    signedInState: SignedInState.SYNCING,
    signedInUsername: 'fakeUsername',
    statusAction: StatusAction.NO_ACTION,
  };


  constructor() {
    super([
      'didNavigateAwayFromSyncPage',
      'didNavigateToSyncPage',
      'getStoredAccounts',
      'getProfileAvatar',
      'getSyncStatus',
      'pauseSync',
      'sendSyncPrefsChanged',
      'sendTrustedVaultBannerStateChanged',
      'setEncryptionPassphrase',
      'setDecryptionPassphrase',
      'setSyncDatatypes',
      'setSyncEncryption',
      'signOut',
      'startSignIn',
      'startSyncingWithEmail',
      'turnOnSync',
      'turnOffSync',
      'SetChromeSigninUserChoiceInfo',
      'GetChromeSigninUserChoice',
      'didNavigateToAccountSettingsPage',
      'setSyncDatatype',
      'startPasskeyUnlock',
    ]);
  }

  getSyncStatus(): Promise<SyncStatus> {
    this.methodCalled('getSyncStatus');
    return Promise.resolve(this.syncStatus_);
  }

  getStoredAccounts(): Promise<StoredAccount[]> {
    this.methodCalled('getStoredAccounts');
    return Promise.resolve(this.storedAccounts_);
  }

  getProfileAvatar() {
    this.methodCalled('getProfileAvatar');
    return Promise.resolve(this.profileAvatarURL_);
  }

  signOut(deleteProfile: boolean): void {
    this.methodCalled('signOut', deleteProfile);
  }

  pauseSync(): void {
    this.methodCalled('pauseSync');
  }

  startSignIn(accessPoint: ChromeSigninAccessPoint): void {
    this.methodCalled('startSignIn', accessPoint);
  }

  startSyncingWithEmail(email: string, isDefaultPromoAccount: boolean): void {
    this.methodCalled('startSyncingWithEmail', [email, isDefaultPromoAccount]);
  }

  turnOnSync(): void {
    this.methodCalled('turnOnSync');
  }

  turnOffSync(): void {
    this.methodCalled('turnOffSync');
  }

  didNavigateToSyncPage(): void {
    this.methodCalled('didNavigateToSyncPage');
  }

  didNavigateAwayFromSyncPage(abort: boolean): void {
    this.methodCalled('didNavigateAwayFromSyncPage', abort);
  }

  setSyncDatatypes(syncPrefs: SyncPrefs): Promise<PageStatus> {
    this.methodCalled('setSyncDatatypes', syncPrefs);
    return Promise.resolve(PageStatus.CONFIGURE);
  }

  setSyncEncryption(syncPrefs: SyncPrefs): Promise<PageStatus> {
    this.methodCalled('setSyncEncryption', syncPrefs);
    return Promise.resolve(PageStatus.CONFIGURE);
  }

  sendTrustedVaultBannerStateChanged(): void {
    this.methodCalled('sendTrustedVaultBannerStateChanged');
  }
  setEncryptionPassphrase(passphrase: string): Promise<boolean> {
    this.methodCalled('setEncryptionPassphrase', passphrase);
    return Promise.resolve(true);
  }

  setDecryptionPassphrase(passphrase: string): Promise<boolean> {
    this.methodCalled('setDecryptionPassphrase', passphrase);
    return Promise.resolve(true);
  }

  sendSyncPrefsChanged(): void {
    this.methodCalled('sendSyncPrefsChanged');
  }

  setChromeSigninUserChoice(): void {
    this.methodCalled('SetChromeSigninUserChoice');
  }

  getChromeSigninUserChoiceInfo(): Promise<ChromeSigninUserChoiceInfo> {
    this.methodCalled('SetChromeSigninUserChoiceInfo');
    return Promise.resolve({
      shouldShowSettings: false,
      choice: ChromeSigninUserChoice.NO_CHOICE,
      signedInEmail: '',
    });
  }

  attemptUserExit(): void {}

  openActivityControlsUrl(): void {}

  startKeyRetrieval(): void {}

  startPasskeyUnlock(): void {
    this.methodCalled('startPasskeyUnlock');
  }

  showSyncPassphraseDialog(): void {}

  showBookmarkLimitExceededHelp(): void {}

  didNavigateToAccountSettingsPage(): void {
    this.methodCalled('didNavigateToAccountSettingsPage');
  }

  setSyncDatatype(pref: UserSelectableType, value: boolean):
      Promise<PageStatus> {
    this.methodCalled('setSyncDatatype', pref, value);
    return Promise.resolve(PageStatus.CONFIGURE);
  }
}
