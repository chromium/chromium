// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {MultiDeviceSetupRemote} from '//resources/mojo/chromeos/ash/services/multidevice_setup/public/mojom/multidevice_setup.mojom-webui.js';
import {EventTypeForDebugging, MultiDeviceSetup} from '//resources/mojo/chromeos/ash/services/multidevice_setup/public/mojom/multidevice_setup.mojom-webui.js';

import {Logs} from './logs.js';
import {WebUI} from './webui.js';

/**
 * An object containing information about the Chromebook's latest Enrollment or
 * DeviceSync call to the CryptAuth server.
 */
interface SyncState {
  lastSuccessTime: number;
  nextRefreshTime?: number|null;
  recoveringFromFailure: boolean;
  operationInProgress: boolean;
}

interface RemoteState {
  userPresent: number;
  secureScreenLock: number;
  trustAgent: number;
}

/**
 * An object containing data for devices returned by CryptAuth DeviceSync.
 */
interface RemoteDevice {
  publicKey: string;
  publicKeyTruncated: string;
  friendlyDeviceName: string;
  noPiiName: string;
  unlockKey: boolean;
  hasMobileHotspot: boolean;
  connectionStatus: string;
  featureStates: string;
  remoteState?: RemoteState;
  isArcPlusPlusEnrollment?: boolean;
  isPixelPhone?: boolean;
  bluetoothAddress?: string;
}

const ProximityAuth: {
  cryptauthController_: CryptAuthController|null,
  remoteDevicesController_: DeviceListController|null,
  init(): void,
} = {
  cryptauthController_: null,
  remoteDevicesController_: null,

  /**
   * Initializes all UI elements of the ProximityAuth debug page.
   */
  init(): void {
    ProximityAuth.cryptauthController_ = new CryptAuthController();
    ProximityAuth.remoteDevicesController_ = new DeviceListController(
        document.querySelector<HTMLElement>('#remote-devices-control')!);
    WebUI.getLocalState();
  },
};

/**
 * Controller for the CryptAuth controls section.
 */
class CryptAuthController {
  private elements_: {
    localDeviceId: HTMLElement,
    enrollmentTitle: HTMLElement,
    lastEnrollment: HTMLElement,
    nextEnrollment: HTMLElement,
    enrollmentButton: HTMLElement,
    deviceSyncTitle: HTMLElement,
    lastDeviceSync: HTMLElement,
    nextDeviceSync: HTMLElement,
    deviceSyncButton: HTMLElement,
    newUserNotifButton: HTMLElement,
    existingUserNewHostNotifButton: HTMLElement,
    existingUserNewChromebookNotifButton: HTMLElement,
  };
  private multiDeviceSetup_: MultiDeviceSetupRemote;

  constructor() {
    this.elements_ = {
      localDeviceId: document.querySelector<HTMLElement>('#local-device-id')!,
      enrollmentTitle: document.querySelector<HTMLElement>('#enrollment-title')!
      ,
      lastEnrollment: document.querySelector<HTMLElement>('#last-enrollment')!,
      nextEnrollment: document.querySelector<HTMLElement>('#next-enrollment')!,
      enrollmentButton:
          document.querySelector<HTMLElement>('#force-enrollment')!,
      deviceSyncTitle:
          document.querySelector<HTMLElement>('#device-sync-title')!,
      lastDeviceSync: document.querySelector<HTMLElement>('#last-device-sync')!,
      nextDeviceSync: document.querySelector<HTMLElement>('#next-device-sync')!,
      deviceSyncButton:
          document.querySelector<HTMLElement>('#force-device-sync')!,
      newUserNotifButton:
          document.querySelector<HTMLElement>('#show-new-user-notif')!,
      existingUserNewHostNotifButton: document.querySelector<HTMLElement>(
          '#show-existing-user-new-host-notif')!,
      existingUserNewChromebookNotifButton: document.querySelector<HTMLElement>(
          '#show-existing-user-new-chromebook-notif')!,
    };

    this.elements_.enrollmentButton.onclick = this.forceEnrollment_.bind(this);
    this.elements_.deviceSyncButton.onclick = this.forceDeviceSync_.bind(this);
    this.elements_.newUserNotifButton.onclick =
        this.showNewUserNotification_.bind(this);
    this.elements_.existingUserNewHostNotifButton.onclick =
        this.showExistingUserNewHostNotification_.bind(this);
    this.elements_.existingUserNewChromebookNotifButton.onclick =
        this.showExistingUserNewChromebookNotification_.bind(this);

    this.multiDeviceSetup_ = MultiDeviceSetup.getRemote();
  }

  /**
   * Sets the local device's ID. Note that this value is truncated since the
   * full value is very long and does not cleanly fit on the screen.
   */
  setLocalDeviceId(deviceIdTruncated: string): void {
    this.elements_.localDeviceId.textContent = deviceIdTruncated;
  }

  /**
   * Update the enrollment state in the UI.
   */
  updateEnrollmentState(state: SyncState): void {
    this.elements_.lastEnrollment.textContent =
        this.getLastSyncTimeString_(state, 'Never enrolled');
    this.elements_.nextEnrollment.textContent =
        this.getNextRefreshString_(state);

    if (state.recoveringFromFailure) {
      this.elements_.enrollmentTitle.setAttribute('state', 'failure');
    } else if (state.operationInProgress) {
      this.elements_.enrollmentTitle.setAttribute('state', 'in-progress');
    } else {
      this.elements_.enrollmentTitle.setAttribute('state', 'synced');
    }
  }

  /**
   * Updates the device sync state in the UI.
   */
  updateDeviceSyncState(state: SyncState): void {
    this.elements_.lastDeviceSync.textContent =
        this.getLastSyncTimeString_(state, 'Never synced');
    this.elements_.nextDeviceSync.textContent =
        this.getNextRefreshString_(state);

    if (state.recoveringFromFailure) {
      this.elements_.deviceSyncTitle.setAttribute('state', 'failure');
    } else if (state.operationInProgress) {
      this.elements_.deviceSyncTitle.setAttribute('state', 'in-progress');
    } else {
      this.elements_.deviceSyncTitle.setAttribute('state', 'synced');
    }
  }

  /**
   * Returns the formatted string of the time of the last sync to be displayed.
   */
  private getLastSyncTimeString_(
      syncState: SyncState, neverSyncedString: string): string {
    if (syncState.lastSuccessTime === 0) {
      return neverSyncedString;
    }
    const date = new Date(syncState.lastSuccessTime);
    return date.toLocaleDateString() + ' ' + date.toLocaleTimeString();
  }

  /**
   * Returns the formatted string of the next time to refresh to be displayed.
   */
  private getNextRefreshString_(syncState: SyncState): string {
    const deltaMillis = syncState.nextRefreshTime;
    if (deltaMillis === null || deltaMillis === undefined) {
      return 'unknown';
    }
    if (deltaMillis === 0) {
      return 'sync in progress...';
    }

    const seconds = deltaMillis / 1000;
    if (seconds < 60) {
      return Math.round(seconds) + ' seconds to refresh';
    }

    const minutes = seconds / 60;
    if (minutes < 60) {
      return Math.round(minutes) + ' minutes to refresh';
    }

    const hours = minutes / 60;
    if (hours < 24) {
      return Math.round(hours) + ' hours to refresh';
    }

    const days = hours / 24;
    return Math.round(days) + ' days to refresh';
  }

  /**
   * Forces a CryptAuth enrollment on button click.
   */
  private forceEnrollment_(): void {
    WebUI.forceEnrollment();
  }

  /**
   * Forces a device sync on button click.
   */
  private forceDeviceSync_(): void {
    WebUI.forceDeviceSync();
  }

  /**
   * Shows the "new user, potential host exists" notification.
   */
  private showNewUserNotification_(): void {
    this.showMultiDeviceSetupPromoNotification_(
        EventTypeForDebugging.kNewUserPotentialHostExists);
  }

  /**
   * Shows the "existing user, new host" notification.
   */
  private showExistingUserNewHostNotification_(): void {
    this.showMultiDeviceSetupPromoNotification_(
        EventTypeForDebugging.kExistingUserConnectedHostSwitched);
  }

  /**
   * Shows the "existing user, new Chromebook" notification.
   */
  private showExistingUserNewChromebookNotification_(): void {
    this.showMultiDeviceSetupPromoNotification_(
        EventTypeForDebugging.kExistingUserNewChromebookAdded);
  }

  /**
   * Shows a "MultiDevice Setup" notification of the given type.
   */
  private showMultiDeviceSetupPromoNotification_(type: EventTypeForDebugging):
      void {
    this.multiDeviceSetup_.triggerEventForDebugging(type)
        .then((responseParams) => {
          if (responseParams.success) {
            console.log(
                'Successfully triggered notification for type ' + type + '.');
          } else {
            console.error(
                'Failed to trigger notification for type ' + type +
                '; no NotificationPresenter has been registered.');
          }
        })
        .catch((error: unknown) => {
          console.error('Failed to trigger notification type. ' + error);
        });
  }
}

/**
 * Controller for a list of remote devices. These lists are displayed in a
 * number of locations on the debug page.
 */
class DeviceListController {
  private rootElement_: HTMLElement;
  private remoteDeviceTemplate_: HTMLTemplateElement;

  constructor(rootElement: HTMLElement) {
    this.rootElement_ = rootElement;
    this.remoteDeviceTemplate_ =
        document.querySelector<HTMLTemplateElement>('#remote-device-template')!;
  }

  /**
   * Updates the UI with the given remote devices.
   */
  updateRemoteDevices(remoteDevices: RemoteDevice[]): void {
    const existingItems = this.rootElement_.querySelectorAll('.remote-device');
    for (const item of existingItems) {
      item.remove();
    }

    for (const remoteDevice of remoteDevices) {
      this.rootElement_.appendChild(this.createRemoteDeviceItem_(remoteDevice));
    }

    this.rootElement_.setAttribute(
        'device-count', String(remoteDevices.length));
  }

  /**
   * Creates a DOM element for a given remote device.
   */
  private createRemoteDeviceItem_(remoteDevice: RemoteDevice): Node {
    const isUnlockKey = remoteDevice.unlockKey;
    const hasMobileHotspot = remoteDevice.hasMobileHotspot;
    const isArcPlusPlusEnrollment = !!remoteDevice.isArcPlusPlusEnrollment;
    const isPixelPhone = !!remoteDevice.isPixelPhone;

    const t = this.remoteDeviceTemplate_.content;
    t.querySelector('.device-connection-status')!.setAttribute(
        'state', remoteDevice.connectionStatus);
    t.querySelector('.device-name')!.textContent =
        remoteDevice.friendlyDeviceName;
    t.querySelector('.no-pii-name')!.textContent = remoteDevice.noPiiName;
    t.querySelector('.device-id')!.textContent =
        remoteDevice.publicKeyTruncated;
    t.querySelector('.software-features')!.textContent =
        remoteDevice.featureStates;
    t.querySelector('.is-unlock-key')!.textContent = String(isUnlockKey);
    t.querySelector('.supports-mobile-hotspot')!.textContent =
        String(hasMobileHotspot);
    t.querySelector('.is-arc-plus-plus-enrollment')!.textContent =
        String(isArcPlusPlusEnrollment);
    t.querySelector('.is-pixel-phone')!.textContent = String(isPixelPhone);
    if (remoteDevice.bluetoothAddress) {
      t.querySelector('.bluetooth-address-row')!.classList.remove('hidden');
      t.querySelector('.bluetooth-address')!.textContent =
          remoteDevice.bluetoothAddress;
    }

    return document.importNode(this.remoteDeviceTemplate_.content, true);
  }
}

/**
 * Interface for the native WebUI to call into our JS.
 */
const LocalStateInterface = {
  onGotLocalState(
      localDeviceId: string, enrollmentState: SyncState,
      deviceSyncState: SyncState, remoteDevices: RemoteDevice[]): void {
    LocalStateInterface.setLocalDeviceId(localDeviceId);
    LocalStateInterface.onEnrollmentStateChanged(enrollmentState);
    LocalStateInterface.onDeviceSyncStateChanged(deviceSyncState);
    LocalStateInterface.onRemoteDevicesChanged(remoteDevices);
  },

  setLocalDeviceId(localDeviceId: string): void {
    ProximityAuth.cryptauthController_!.setLocalDeviceId(localDeviceId);
  },

  onEnrollmentStateChanged(enrollmentState: SyncState): void {
    ProximityAuth.cryptauthController_!.updateEnrollmentState(enrollmentState);
  },

  onDeviceSyncStateChanged(deviceSyncState: SyncState): void {
    ProximityAuth.cryptauthController_!.updateDeviceSyncState(deviceSyncState);
  },

  onRemoteDevicesChanged(remoteDevices: RemoteDevice[]): void {
    ProximityAuth.remoteDevicesController_!.updateRemoteDevices(remoteDevices);
  },
};
Object.assign(window, {LocalStateInterface});

document.addEventListener('DOMContentLoaded', () => {
  WebUI.onWebContentsInitialized();
  Logs.init();
  ProximityAuth.init();
});
