// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {CpuPerformanceInfo, PerformanceBrowserProxy} from 'chrome://settings/settings.js';
import {TestBrowserProxy} from 'chrome://webui-test/test_browser_proxy.js';

export class TestPerformanceBrowserProxy extends TestBrowserProxy implements
    PerformanceBrowserProxy {
  private currentSites_: string[] = [];
  private deviceHasBatteryPromise_: Promise<boolean>|null = null;
  private validationResults_: Record<string, boolean> = {};
  private cpuPerformanceInfo_: CpuPerformanceInfo = {
    hardwareTier: 0,
    model: '',
    cores: 0,
  };

  constructor() {
    super([
      'getCpuPerformanceInfo',
      'getCurrentOpenSites',
      'getDeviceHasBattery',
      'openFeedbackDialog',
      'validateTabDiscardExceptionRule',
    ]);
  }

  setCpuPerformanceInfo(info: CpuPerformanceInfo) {
    this.cpuPerformanceInfo_ = info;
  }

  getCpuPerformanceInfo() {
    this.methodCalled('getCpuPerformanceInfo');
    return Promise.resolve(this.cpuPerformanceInfo_);
  }

  setCurrentOpenSites(currentSites: string[]) {
    this.currentSites_ = currentSites;
  }

  getCurrentOpenSites() {
    this.methodCalled('getCurrentOpenSites');
    return Promise.resolve(this.currentSites_);
  }

  setDeviceHasBatteryPromise(promise: Promise<boolean>) {
    this.deviceHasBatteryPromise_ = promise;
  }

  getDeviceHasBattery() {
    this.methodCalled('getDeviceHasBattery');
    return this.deviceHasBatteryPromise_ ?? Promise.resolve(false);
  }

  openFeedbackDialog(categoryTag: string) {
    this.methodCalled('openFeedbackDialog', categoryTag);
  }

  setValidationResults(results: Record<string, boolean>) {
    this.validationResults_ = results;
  }

  validateTabDiscardExceptionRule(rule: string) {
    this.methodCalled('validateTabDiscardExceptionRule', rule);
    return Promise.resolve(this.validationResults_[rule] ?? true);
  }
}
