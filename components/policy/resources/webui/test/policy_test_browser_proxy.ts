// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// <if expr="is_ios">
import 'chrome://resources/js/ios/web_ui.js';

// </if>

import {addWebUiListener, sendWithPromise} from 'chrome://resources/js/cr.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';

import {BrowserProxy} from './../browser_proxy.js';
import {PolicyLevel, PolicyScope, PolicyValueType} from './../policy.mojom-webui.js';

const policyPageMojoMigrationEnabled =
    loadTimeData.getBoolean('policyPageMojoMigrationEnabled');

/**
 * Must be kept in sync with the C++ enum of the same name (see
 * components/policy/core/common/policy_types.h).
 */
export enum PolicySource {
  SOURCE_ENTERPRISE_DEFAULT_VAL = 0,
  SOURCE_COMMAND_LINE_VAL = 1,
  SOURCE_CLOUD_VAL = 2,
  SOURCE_ACTIVE_DIRECTORY_VAL = 3,
  SOURCE_PLATFORM_VAL = 5,
  SOURCE_MERGED_VAL = 7,
  SOURCE_CLOUD_FROM_ASH_VAL = 8,
  SOURCE_RESTRICTED_MANAGED_GUEST_SESSION_OVERRIDE_VAL = 9,
}

export enum Presets {
  PRESET_CUSTOM,
  PRESET_CBCM,
  PRESET_LOCAL_MACHINE,
  PRESET_CLOUD_ACCOUNT,
}

export type PolicySchema = Record<string, Record<string, PolicyValueType>>;

// Object mapping policy information types to their values.
export interface PolicyInfo {
  namespace: string;
  name: string;
  source: PolicySource;
  scope: PolicyScope;
  level: PolicyLevel;
  value: unknown;
  // True when `value` is already the raw string from a row's input field
  // (during DOM state synchronization) rather than a parsed JSON value.
  rawValue?: boolean;
}

export const SourceNamesToValues: {[key: string]: PolicySource} = {
  sourceEnterpriseDefault: PolicySource.SOURCE_ENTERPRISE_DEFAULT_VAL,
  commandLine: PolicySource.SOURCE_COMMAND_LINE_VAL,
  cloud: PolicySource.SOURCE_CLOUD_VAL,
  sourceActiveDirectory: PolicySource.SOURCE_ACTIVE_DIRECTORY_VAL,
  platform: PolicySource.SOURCE_PLATFORM_VAL,
  merged: PolicySource.SOURCE_MERGED_VAL,
  cloud_from_ash: PolicySource.SOURCE_CLOUD_FROM_ASH_VAL,
  restrictedManagedGuestSessionOverride:
      PolicySource.SOURCE_RESTRICTED_MANAGED_GUEST_SESSION_OVERRIDE_VAL,
};

export const ScopeNamesToValues: {[key: string]: PolicyScope} = {
  user: PolicyScope.kUser,
  machine: PolicyScope.kMachine,
};

export const LevelNamesToValues: {[key: string]: PolicyLevel} = {
  recommended: PolicyLevel.kRecommended,
  mandatory: PolicyLevel.kMandatory,
};

const LEGACY_TYPE_TO_MOJO_VALUE_TYPE: Record<string, PolicyValueType> = {
  'boolean': PolicyValueType.kBoolean,
  'integer': PolicyValueType.kInteger,
  'number': PolicyValueType.kNumber,
  'string': PolicyValueType.kString,
  'list': PolicyValueType.kList,
  'dictionary': PolicyValueType.kDictionary,
};

// Converts a string-typed schema (from `initialSchema` loadTimeData or the
// legacy 'schema-updated' WebUI event) to the Mojo `PolicyValueType` enum map.
export function convertLegacySchema(
    legacySchema: Record<string, Record<string, string>>|null): PolicySchema {
  if (!legacySchema) {
    return {};
  }
  const result: PolicySchema = {};
  for (const [namespace, policies] of Object.entries(legacySchema)) {
    const convertedPolicies: Record<string, PolicyValueType> = {};
    for (const [policyName, policyType] of Object.entries(policies)) {
      convertedPolicies[policyName] =
          LEGACY_TYPE_TO_MOJO_VALUE_TYPE[policyType] ?? PolicyValueType.kString;
    }
    result[namespace] = convertedPolicies;
  }
  return result;
}

export namespace PolicyTestBrowserProxy {
  export function applyTestPolicies(
      policies: string, profileSeparationResponse: string) {
    if (policyPageMojoMigrationEnabled) {
      return BrowserProxy.getInstance().handler.setLocalTestPolicies(
          policies, profileSeparationResponse);
    } else {
      return sendWithPromise(
          'setLocalTestPolicies', policies, profileSeparationResponse);
    }
  }

  export function listenForSchemaUpdated(
      callback: (schema: PolicySchema) => void) {
    if (policyPageMojoMigrationEnabled) {
      BrowserProxy.getInstance().callbackRouter.schemaUpdated.addListener(
          callback);
    } else {
      addWebUiListener(
          'schema-updated',
          (schema: Record<string, Record<string, string>>) => {
            callback(convertLegacySchema(schema));
          });
    }
  }

  export function listenPoliciesUpdates() {
    if (!policyPageMojoMigrationEnabled) {
      return sendWithPromise('listenPoliciesUpdates');
    }
    return Promise.resolve();
  }

  export function revertTestPolicies() {
    if (policyPageMojoMigrationEnabled) {
      BrowserProxy.getInstance().handler.revertLocalTestPolicies();
    } else {
      chrome.send('revertLocalTestPolicies');
    }
  }

  export function restartWithTestPolicies(jsonString: string) {
    if (policyPageMojoMigrationEnabled) {
      BrowserProxy.getInstance().handler.restartBrowser(jsonString);
    } else {
      chrome.send('restartBrowser', [jsonString]);
    }
  }

  export function setUserAffiliation(affiliation: boolean) {
    if (policyPageMojoMigrationEnabled) {
      return BrowserProxy.getInstance().handler.setUserAffiliated(affiliation);
    } else {
      return sendWithPromise('setUserAffiliation', affiliation);
    }
  }

  export async function getAppliedTestPolicies(): Promise<PolicyInfo[]> {
    let policies: string;
    if (policyPageMojoMigrationEnabled) {
      policies =
          (await BrowserProxy.getInstance().handler.getAppliedTestPolicies())
              .policies;
    } else {
      policies = await sendWithPromise('getAppliedTestPolicies');
    }
    if (!policies.length) {
      return [];
    }
    return JSON.parse(policies);
  }
}
