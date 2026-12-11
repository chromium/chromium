// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// clang-format off
import type {ResolverOption, SecureDnsSetting, SecurityPageBrowserProxy} from 'chrome://settings/settings.js';
import {SecureDnsMode, SecureDnsUiManagementMode} from 'chrome://settings/settings.js';
import {assertFalse} from 'chrome://webui-test/chai_assert.js';
import {TestBrowserProxy} from 'chrome://webui-test/test_browser_proxy.js';

// clang-format on

export class TestSecurityPageBrowserProxy extends TestBrowserProxy implements
    SecurityPageBrowserProxy {
  secureDnsSetting: SecureDnsSetting;
  private secureDnsSettingPromise_: Promise<SecureDnsSetting>|null = null;
  private resolverList_: ResolverOption[];
  private isValidConfigResults_: {[config: string]: boolean} = {};
  private probeConfigResults_: {[config: string]: boolean} = {};

  constructor() {
    super([
      'getSecureDnsResolverList',
      'getSecureDnsSetting',
      'isValidConfig',
      'probeConfig',
    ]);

    this.secureDnsSetting = {
      mode: SecureDnsMode.AUTOMATIC,
      config: '',
      managementMode: SecureDnsUiManagementMode.NO_OVERRIDE,
      // <if expr="not is_chromeos">
      showOptions: true,
      // </if>
      // <if expr="is_chromeos">
      osMode: SecureDnsMode.AUTOMATIC,
      osConfig: '',
      dohWithIdentifiersActive: false,
      configForDisplay: '',
      dohDomainConfigSet: false,
      // </if>
    };

    this.resolverList_ = [{name: 'Custom', value: 'custom', policy: ''}];
  }

  /**
   * Sets the resolver list that will be returned when getSecureDnsResolverList
   * is called.
   */
  setResolverList(resolverList: ResolverOption[]) {
    this.resolverList_ = resolverList;
  }

  getSecureDnsResolverList(): Promise<ResolverOption[]> {
    this.methodCalled('getSecureDnsResolverList');
    return Promise.resolve(this.resolverList_);
  }

  /**
   * Makes getSecureDnsSetting() return `promise`, so that a test can control
   * when the setting arrives.
   */
  setSecureDnsSettingPromise(promise: Promise<SecureDnsSetting>) {
    this.secureDnsSettingPromise_ = promise;
  }

  getSecureDnsSetting(): Promise<SecureDnsSetting> {
    this.methodCalled('getSecureDnsSetting');
    return this.secureDnsSettingPromise_ ??
        Promise.resolve(this.secureDnsSetting);
  }

  /** Sets the return value for the next isValidConfig call. */
  setIsValidConfigResult(entry: string, result: boolean) {
    this.isValidConfigResults_[entry] = result;
  }

  isValidConfig(entry: string): Promise<boolean> {
    this.methodCalled('isValidConfig', entry);
    // Prohibit unexpected validations.
    const result = this.isValidConfigResults_[entry];
    assertFalse(result === undefined);
    return Promise.resolve(result || false);
  }

  /** Sets the return value for the next probeConfig call. */
  setProbeConfigResult(entry: string, result: boolean) {
    this.probeConfigResults_[entry] = result;
  }

  probeConfig(entry: string): Promise<boolean> {
    this.methodCalled('probeConfig', entry);
    // Prohibit unexpected probes.
    const result = this.probeConfigResults_[entry];
    assertFalse(result === undefined);
    return Promise.resolve(result || false);
  }
}
