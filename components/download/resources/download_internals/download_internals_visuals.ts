// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {assertNotReachedCase} from 'chrome://resources/js/assert.js';

import type {ServiceEntry, ServiceRequest} from './download_internals_browser_proxy.js';
import {DriverEntryState, ServiceEntryResult, ServiceEntryState, ServiceRequestResult} from './download_internals_browser_proxy.js';

export function getOngoingServiceEntryClass(entry: ServiceEntry) {
  switch (entry.state) {
    case ServiceEntryState.NEW:
      return 'service-entry-new';
    case ServiceEntryState.AVAILABLE:
      return 'service-entry-available';
    case ServiceEntryState.ACTIVE:
      if (entry.driver == null || !entry.driver.paused ||
          entry.driver.state === DriverEntryState.INTERRUPTED) {
        return 'service-entry-active';
      } else {
        return 'service-entry-blocked';
      }
    case ServiceEntryState.PAUSED:
      return 'service-entry-paused';
    case ServiceEntryState.COMPLETE:
      return 'service-entry-success';
    default:
      assertNotReachedCase(entry.state);
  }
}

export function getFinishedServiceEntryClass(entry: ServiceEntry) {
  switch (entry.result) {
    case ServiceEntryResult.SUCCEED:
      return 'service-entry-success';
    case ServiceEntryResult.FAIL:
    case ServiceEntryResult.ABORT:
    case ServiceEntryResult.TIMEOUT:
    case ServiceEntryResult.UNKNOWN:
    case ServiceEntryResult.CANCEL:
    case ServiceEntryResult.OUT_OF_RETRIES:
    case ServiceEntryResult.OUT_OF_RESUMPTIONS:
    case undefined:
      return 'service-entry-fail';
    default:
      assertNotReachedCase(entry.result);
  }
}

export function getServiceRequestClass(request: ServiceRequest) {
  switch (request.result) {
    case ServiceRequestResult.ACCEPTED:
      return 'service-entry-success';
    case ServiceRequestResult.BACKOFF:
    case ServiceRequestResult.CLIENT_CANCELLED:
      return 'service-entry-blocked';
    case ServiceRequestResult.UNEXPECTED_CLIENT:
    case ServiceRequestResult.UNEXPECTED_GUID:
    case ServiceRequestResult.INTERNAL_ERROR:
      return 'service-entry-fail';
    default:
      assertNotReachedCase(request.result);
  }
}
