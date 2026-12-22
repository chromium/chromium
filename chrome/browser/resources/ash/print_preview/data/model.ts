// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {assert, assertNotReachedCase} from 'chrome://resources/js/assert.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {PromiseResolver} from 'chrome://resources/js/promise_resolver.js';
import {PolymerElement} from 'chrome://resources/polymer/v3_0/polymer/polymer_bundled.min.js';

import type {Policies} from '../native_layer.js';
import {BackgroundGraphicsModeRestriction, ColorModeRestriction, DuplexModeRestriction, PinModeRestriction} from '../native_layer.js';
import type {Range} from '../print_preview_utils.js';

import type {CapabilityWithReset, Cdd, CddCapabilities, ColorOption, DpiOption, DuplexOption, MediaSizeOption, MediaTypeOption} from './cdd.js';
import {DuplexType} from './cdd.js';
import type {Destination, RecentDestination} from './destination_cros.js';
import {DestinationOrigin, GooglePromotedDestinationId, PrinterType} from './destination_cros.js';
import type {DocumentSettings} from './document_info.js';
import {IPP_PRINT_QUALITY, managedPrintOptionsDuplexToCdd, managedPrintOptionsLayoutToCdd, managedPrintOptionsQualityToIpp} from './managed_print_options_cros.js';
import type {Margins, MarginsSetting} from './margins.js';
import {CustomMarginsOrientation, MarginsType} from './margins.js';
import {PrinterStatusReason} from './printer_status_cros.js';
import {ScalingType} from './scaling.js';
import type {Size} from './size.js';

/**
 * |key| is the field in the serialized settings state that corresponds to the
 * setting, or an empty string if the setting should not be saved in the
 * serialized state.
 */
export interface Setting<T = unknown> {
  value: T;
  unavailableValue: T;
  valid: boolean;
  available: boolean;
  // This property is set to true when this setting has a single value allowed
  // by a group/OU-wide policy (e.g. PrintingAllowedDuplexModes). These
  // restrictions will be applied to all the printers available for a user.
  // The property is set to false otherwise.
  setByGlobalPolicy: boolean;
  // This property is set to true when this setting has a single value allowed
  // by a per-printer job options policy. These restrictions are
  // destination-specific and are applied only to the current printer.
  // The property is set to false otherwise.
  setByDestinationPolicy: boolean;
  setFromUi: boolean;
  key: keyof SerializedSettings|'';
  updatesPreview: boolean;
  policyDefaultValue?: T;
}

export interface Settings {
  pages: Setting<number[]>;
  copies: Setting<number>;
  collate: Setting<boolean>;
  layout: Setting<boolean>;
  color: Setting<boolean>;
  customMargins: Setting<Partial<MarginsSetting>>;
  mediaSize: Setting<Partial<MediaSizeOption>>;
  borderless: Setting<boolean>;
  mediaType: Setting<Partial<MediaTypeOption>>;
  margins: Setting<MarginsType>;
  dpi: Setting<Partial<DpiOption>>;
  scaling: Setting<string>;
  scalingType: Setting<ScalingType>;
  scalingTypePdf: Setting<ScalingType>;
  duplex: Setting<boolean>;
  duplexShortEdge: Setting<boolean>;
  cssBackground: Setting<boolean>;
  selectionOnly: Setting<boolean>;
  headerFooter: Setting<boolean>;
  rasterize: Setting<boolean>;
  vendorItems: Setting<Record<string, string|number|boolean>>;
  otherOptions: Setting<null>;
  ranges: Setting<Range[]>;
  pagesPerSheet: Setting<number>;
  pin: Setting<boolean>;
  pinValue: Setting<string>;
  recentDestinations: Setting<RecentDestination[]>;
}

export interface SerializedSettings {
  version: number;
  recentDestinations?: RecentDestination[];
  dpi?: DpiOption;
  mediaSize?: MediaSizeOption;
  borderless?: boolean;
  mediaType?: MediaTypeOption;
  marginsType?: MarginsType;
  customMargins?: MarginsSetting;
  isColorEnabled?: boolean;
  isDuplexEnabled?: boolean;
  isDuplexShortEdge?: boolean;
  isHeaderFooterEnabled?: boolean;
  isLandscapeEnabled?: boolean;
  isCollateEnabled?: boolean;
  isCssBackgroundEnabled?: boolean;
  scaling?: string;
  scalingType?: ScalingType;
  scalingTypePdf?: ScalingType;
  vendorOptions?: Record<string, string|number|boolean>;
  isPinEnabled?: boolean;
  pinValue?: string;
}

export interface PolicyEntry<T = unknown> {
  value: T;
  managed: boolean;
  applyOnDestinationUpdate: boolean;
}

export interface PolicyObjectEntry {
  defaultMode?: unknown;
  allowedMode?: unknown;
  value?: number;
}

export interface PolicySettings {
  headerFooter?: PolicyEntry<boolean>;
  cssBackground?: PolicyEntry<boolean>;
  mediaSize?: PolicyEntry<{width: number, height: number}>;
  sheets?: PolicyEntry<number>;
  color?: PolicyEntry<ColorModeRestriction>;
  duplex?: PolicyEntry<DuplexModeRestriction>;
  pin?: PolicyEntry<PinModeRestriction>;
  printPdfAsImageAvailability?: PolicyEntry<boolean>;
  printPdfAsImage?: PolicyEntry<boolean>;
}

interface CloudJobTicketPrint {
  page_orientation?: object;
  dpi?: object;
  vendor_ticket_item?: object[];
  copies?: object;
  media_size?: object;
  duplex?: object;
  color?: {vendor_id?: string, type?: string};
  collate?: object;
}

interface CloudJobTicket {
  version: string;
  print: CloudJobTicketPrint;
}

export interface MediaSizeValue {
  width_microns: number;
  height_microns: number;
  imageable_area_left_microns?: number;
  imageable_area_bottom_microns?: number;
  imageable_area_right_microns?: number;
  imageable_area_top_microns?: number;
  has_borderless_variant?: boolean;
}

export interface Ticket {
  collate: boolean;
  color: number;
  copies: number;
  deviceName: string;
  dpiHorizontal: number;
  dpiVertical: number;
  duplex: DuplexMode;
  headerFooterEnabled: boolean;
  landscape: boolean;
  marginsType: MarginsType;
  mediaSize: MediaSizeValue;
  pagesPerSheet: number;
  previewModifiable: boolean;
  printerType: PrinterType;
  rasterizePDF: boolean;
  scaleFactor: number;
  scalingType: ScalingType;
  shouldPrintBackgrounds: boolean;
  shouldPrintSelectionOnly: boolean;
  borderless?: boolean;
  mediaType?: string;
  advancedSettings?: object;
  capabilities?: string;
  marginsCustom?: MarginsSetting;
  openPDFInPreview?: boolean;
  pinValue?: string;
  ticket?: string;
}

export type PrintTicket = Ticket&{
  dpiDefault: boolean,
  pageCount: number,
  pageHeight: number,
  pageWidth: number,
  printerManuallySelected: boolean,
  printToGoogleDrive: boolean,
  showSystemDialog: boolean,
  printerStatusReason?: PrinterStatusReason,
};

/**
 * Constant values matching printing::DuplexMode enum.
 */
export enum DuplexMode {
  SIMPLEX = 0,
  LONG_EDGE = 1,
  SHORT_EDGE = 2,
  UNKNOWN_DUPLEX_MODE = -1,
}

let instance: PrintPreviewModelElement|null = null;

let whenReadyResolver: PromiseResolver<void> = new PromiseResolver();

export function getInstance(): PrintPreviewModelElement {
  assert(instance);
  return instance;
}

export function whenReady(): Promise<void> {
  return whenReadyResolver.promise;
}

/**
 * Sticky setting names in alphabetical order.
 */
const STICKY_SETTING_NAMES: Array<keyof Settings> = [
  'recentDestinations',
  'borderless',
  'collate',
  'color',
  'cssBackground',
  'customMargins',
  'dpi',
  'duplex',
  'duplexShortEdge',
  'headerFooter',
  'layout',
  'margins',
  'mediaSize',
  'mediaType',
  'scaling',
  'scalingType',
  'scalingTypePdf',
  'vendorItems',
];
STICKY_SETTING_NAMES.push('pin', 'pinValue');

/**
 * Minimum height of page in microns to allow headers and footers. Should
 * match the value for min_size_printer_units in printing/print_settings.cc
 * so that we do not request header/footer for margins that will be zero.
 */
const MINIMUM_HEIGHT_MICRONS: number = 25400;

/**
 * Helper function for configurePolicySetting_(). Calculates default duplex
 * value based on allowed and default policies. Return undefined when both
 * allowed and default duplex policies are not set.
 * @param allowedMode Duplex allowed mode set by policy.
 * @param defaultMode Duplex default mode set by policy.
 */
function getDuplexDefaultValue(
    allowedMode: DuplexModeRestriction|undefined,
    defaultMode: DuplexModeRestriction|undefined): DuplexModeRestriction|
    undefined {
  if (allowedMode !== DuplexModeRestriction.DUPLEX) {
    return (allowedMode === undefined ||
            allowedMode === DuplexModeRestriction.UNSET) ?
        defaultMode :
        allowedMode;
  }

  // If allowedMode === DUPLEX, then we need to use defaultMode as the
  // default value if it's compliant with allowedMode. Other two-sided modes are
  // also available in this case.
  if (defaultMode === DuplexModeRestriction.SHORT_EDGE ||
      defaultMode === DuplexModeRestriction.LONG_EDGE) {
    return defaultMode;
  }

  // In this case defaultMode is either not set or non-compliant with
  // allowedMode. Note that "DUPLEX" is not a single mode, but a group of modes.
  return DuplexModeRestriction.DUPLEX;
}

function createSettings(): Settings {
  return {
    pages: {
      value: [1],
      unavailableValue: [],
      valid: true,
      available: true,
      setByGlobalPolicy: false,
      setByDestinationPolicy: false,
      setFromUi: false,
      key: '',
      updatesPreview: false,
    },
    copies: {
      value: 1,
      unavailableValue: 1,
      valid: true,
      available: true,
      setByGlobalPolicy: false,
      setByDestinationPolicy: false,
      setFromUi: false,
      key: '',
      updatesPreview: false,
    },
    collate: {
      value: true,
      unavailableValue: false,
      valid: true,
      available: true,
      setByGlobalPolicy: false,
      setByDestinationPolicy: false,
      setFromUi: false,
      key: 'isCollateEnabled',
      updatesPreview: false,
    },
    layout: {
      value: false, /* portrait */
      unavailableValue: false,
      valid: true,
      available: true,
      setByGlobalPolicy: false,
      setByDestinationPolicy: false,
      setFromUi: false,
      key: 'isLandscapeEnabled',
      updatesPreview: true,
    },
    color: {
      value: true, /* color */
      unavailableValue: false,
      valid: true,
      available: true,
      setByGlobalPolicy: false,
      setByDestinationPolicy: false,
      setFromUi: false,
      key: 'isColorEnabled',
      updatesPreview: true,
    },
    mediaSize: {
      value: {},
      unavailableValue: {
        width_microns: 215900,
        height_microns: 279400,
        imageable_area_left_microns: 0,
        imageable_area_bottom_microns: 0,
        imageable_area_right_microns: 215900,
        imageable_area_top_microns: 279400,
      },
      valid: true,
      available: true,
      setByGlobalPolicy: false,
      setByDestinationPolicy: false,
      setFromUi: false,
      key: 'mediaSize',
      updatesPreview: true,
    },
    borderless: {
      value: false,
      unavailableValue: false,
      valid: true,
      available: false,
      setByGlobalPolicy: false,
      setByDestinationPolicy: false,
      setFromUi: false,
      key: 'borderless',
      updatesPreview: true,
    },
    mediaType: {
      value: {},
      unavailableValue: {},
      valid: true,
      available: false,
      setByGlobalPolicy: false,
      setByDestinationPolicy: false,
      setFromUi: false,
      key: 'mediaType',
      updatesPreview: false,
    },
    margins: {
      value: MarginsType.DEFAULT,
      unavailableValue: MarginsType.DEFAULT,
      valid: true,
      available: true,
      setByGlobalPolicy: false,
      setByDestinationPolicy: false,
      setFromUi: false,
      key: 'marginsType',
      updatesPreview: true,
    },
    customMargins: {
      value: {},
      unavailableValue: {},
      valid: true,
      available: true,
      setByGlobalPolicy: false,
      setByDestinationPolicy: false,
      setFromUi: false,
      key: 'customMargins',
      updatesPreview: true,
    },
    dpi: {
      value: {},
      unavailableValue: {},
      valid: true,
      available: true,
      setByGlobalPolicy: false,
      setByDestinationPolicy: false,
      setFromUi: false,
      key: 'dpi',
      updatesPreview: false,
    },
    scaling: {
      value: '100',
      unavailableValue: '100',
      valid: true,
      available: true,
      setByGlobalPolicy: false,
      setByDestinationPolicy: false,
      setFromUi: false,
      key: 'scaling',
      updatesPreview: true,
    },
    scalingType: {
      value: ScalingType.DEFAULT,
      unavailableValue: ScalingType.DEFAULT,
      valid: true,
      available: true,
      setByGlobalPolicy: false,
      setByDestinationPolicy: false,
      setFromUi: false,
      key: 'scalingType',
      updatesPreview: true,
    },
    scalingTypePdf: {
      value: ScalingType.DEFAULT,
      unavailableValue: ScalingType.DEFAULT,
      valid: true,
      available: true,
      setByGlobalPolicy: false,
      setByDestinationPolicy: false,
      setFromUi: false,
      key: 'scalingTypePdf',
      updatesPreview: true,
    },
    duplex: {
      value: true,
      unavailableValue: false,
      valid: true,
      available: true,
      setByGlobalPolicy: false,
      setByDestinationPolicy: false,
      setFromUi: false,
      key: 'isDuplexEnabled',
      updatesPreview: false,
    },
    duplexShortEdge: {
      value: false,
      unavailableValue: false,
      valid: true,
      available: true,
      setByGlobalPolicy: false,
      setByDestinationPolicy: false,
      setFromUi: false,
      key: 'isDuplexShortEdge',
      updatesPreview: false,
    },
    cssBackground: {
      value: false,
      unavailableValue: false,
      valid: true,
      available: true,
      setByGlobalPolicy: false,
      setByDestinationPolicy: false,
      setFromUi: false,
      key: 'isCssBackgroundEnabled',
      updatesPreview: true,
    },
    selectionOnly: {
      value: false,
      unavailableValue: false,
      valid: true,
      available: true,
      setByGlobalPolicy: false,
      setByDestinationPolicy: false,
      setFromUi: false,
      key: '',
      updatesPreview: true,
    },
    headerFooter: {
      value: true,
      unavailableValue: false,
      valid: true,
      available: true,
      setByGlobalPolicy: false,
      setByDestinationPolicy: false,
      setFromUi: false,
      key: 'isHeaderFooterEnabled',
      updatesPreview: true,
    },
    rasterize: {
      value: false,
      unavailableValue: false,
      valid: true,
      available: true,
      setByGlobalPolicy: false,
      setByDestinationPolicy: false,
      setFromUi: false,
      key: '',
      updatesPreview: true,
    },
    vendorItems: {
      value: {},
      unavailableValue: {},
      valid: true,
      available: true,
      setByGlobalPolicy: false,
      setByDestinationPolicy: false,
      setFromUi: false,
      key: 'vendorOptions',
      updatesPreview: false,
    },
    pagesPerSheet: {
      value: 1,
      unavailableValue: 1,
      valid: true,
      available: true,
      setByGlobalPolicy: false,
      setByDestinationPolicy: false,
      setFromUi: false,
      key: '',
      updatesPreview: true,
    },
    // This does not represent a real setting value, and is used only to
    // expose the availability of the other options settings section.
    otherOptions: {
      value: null,
      unavailableValue: null,
      valid: true,
      available: true,
      setByGlobalPolicy: false,
      setByDestinationPolicy: false,
      setFromUi: false,
      key: '',
      updatesPreview: false,
    },
    // This does not represent a real settings value, but is used to
    // propagate the correctly formatted ranges for print tickets.
    ranges: {
      value: [],
      unavailableValue: [],
      valid: true,
      available: true,
      setByGlobalPolicy: false,
      setByDestinationPolicy: false,
      setFromUi: false,
      key: '',
      updatesPreview: true,
    },
    recentDestinations: {
      value: [],
      unavailableValue: [],
      valid: true,
      available: true,
      setByGlobalPolicy: false,
      setByDestinationPolicy: false,
      setFromUi: false,
      key: 'recentDestinations',
      updatesPreview: false,
    },
    pin: {
      value: false,
      unavailableValue: false,
      valid: true,
      available: true,
      setByGlobalPolicy: false,
      setByDestinationPolicy: false,
      setFromUi: false,
      key: 'isPinEnabled',
      updatesPreview: false,
    },
    pinValue: {
      value: '',
      unavailableValue: '',
      valid: true,
      available: true,
      setByGlobalPolicy: false,
      setByDestinationPolicy: false,
      setFromUi: false,
      key: 'pinValue',
      updatesPreview: false,
    },
  };
}


export class PrintPreviewModelElement extends PolymerElement {
  static get is() {
    return 'print-preview-model';
  }

  static get template() {
    return null;
  }

  static get properties() {
    return {
      /**
       * Object containing current settings of Print Preview, for use by Polymer
       * controls.
       * Initialize all settings to available so that more settings always stays
       * in a collapsed state during startup, when document information and
       * printer capabilities may arrive at slightly different times.
       */
      settings: {
        type: Object,
        notify: true,
        value: () => createSettings(),
      },

      settingsManaged: {
        type: Boolean,
        notify: true,
        value: false,
      },

      destination: Object,

      documentSettings: Object,

      margins: Object,

      pageSize: Object,

      maxSheets: {
        type: Number,
        value: 0,
        notify: true,
      },
    };
  }

  static get observers() {
    return [
      'updateSettingsFromDestination_(destination.capabilities)',
      'updateSettingsAvailabilityFromDocumentSettings_(' +
          'documentSettings.isModifiable, documentSettings.isFromArc,' +
          'documentSettings.allPagesHaveCustomSize,' +
          'documentSettings.allPagesHaveCustomOrientation,' +
          'documentSettings.hasSelection)',
      'updateHeaderFooterAvailable_(' +
          'margins, settings.margins.value, settings.mediaSize.value)',

    ];
  }

  declare settings: Settings;
  declare settingsManaged: boolean;
  declare destination: Destination;
  declare documentSettings: DocumentSettings;
  declare margins: Margins;
  declare pageSize: Size;
  declare maxSheets: number;

  private initialized_: boolean = false;
  private stickySettings_: SerializedSettings|null = null;
  private policySettings_: PolicySettings|null = null;
  private lastDestinationCapabilities_: Cdd|null = null;

  override connectedCallback() {
    super.connectedCallback();

    assert(!instance);
    instance = this;
    whenReadyResolver.resolve();
  }

  override disconnectedCallback() {
    super.disconnectedCallback();

    instance = null;
    whenReadyResolver = new PromiseResolver();
  }

  private fire_(eventName: string, detail?: unknown) {
    this.dispatchEvent(
        new CustomEvent(eventName, {bubbles: true, composed: true, detail}));
  }

  getSetting<K extends keyof Settings>(settingName: K): Settings[K] {
    const setting = this.get(settingName, this.settings) as Settings[K];
    assert(setting, 'Setting is missing: ' + settingName);
    return setting;
  }

  /**
   * @param settingName Name of the setting to get the value for.
   * @return The value of the setting, accounting for availability.
   */
  getSettingValue<K extends keyof Settings>(settingName: K):
      Settings[K]['value'] {
    const setting = this.getSetting(settingName);
    return setting.available ? setting.value : setting.unavailableValue;
  }

  /**
   * Updates settings.settingPath to |value|. Fires a preview-setting-changed
   * event if the modification results in a change to the value returned by
   * getSettingValue().
   */
  private setSettingPath_(settingPath: string, value: unknown) {
    const settingName = settingPath.split('.')[0] as keyof Settings;
    const setting = this.getSetting(settingName);
    const oldValue = this.getSettingValue(settingName);
    this.set(`settings.${settingPath}`, value);
    const newValue = this.getSettingValue(settingName);
    if (newValue !== oldValue && setting.updatesPreview) {
      this.fire_('preview-setting-changed');
    }
  }

  /**
   * Sets settings.settingName.value to |value|, unless updating the setting is
   * disallowed by enterprise policy. Fires preview-setting-changed and
   * sticky-setting-changed events if the update impacts the preview or requires
   * an update to sticky settings. Used for setting settings from UI elements.
   * @param settingName Name of the setting to set
   * @param value The value to set the setting to.
   * @param noSticky Whether to avoid stickying the setting. Defaults to false.
   */
  setSetting<K extends keyof Settings>(
      settingName: K, value: Settings[K]['value'], noSticky?: boolean) {
    const setting = this.getSetting(settingName);
    if (setting.setByGlobalPolicy) {
      return;
    }
    const fireStickyEvent = !noSticky && setting.value !== value && setting.key;
    this.setSettingPath_(`${settingName}.value`, value);
    if (!noSticky) {
      this.setSettingPath_(`${settingName}.setFromUi`, true);
    }
    if (fireStickyEvent && this.initialized_) {
      this.fire_('sticky-setting-changed', this.getStickySettings_());
    }
  }

  /**
   * @param settingName Name of the setting to set
   * @param start
   * @param end
   * @param newValue The value to add (if any).
   * @param noSticky Whether to avoid stickying the setting. Defaults to false.
   */
  setSettingSplice(
      settingName: keyof Settings, start: number, end: number,
      newValue: unknown, noSticky?: boolean) {
    const setting = this.getSetting(settingName);
    if (setting.setByGlobalPolicy) {
      return;
    }
    if (newValue) {
      this.splice(`settings.${settingName}.value`, start, end, newValue);
    } else {
      this.splice(`settings.${settingName}.value`, start, end);
    }
    if (!noSticky) {
      this.setSettingPath_(`${settingName}.setFromUi`, true);
    }
    if (!noSticky && setting.key && this.initialized_) {
      this.fire_('sticky-setting-changed', this.getStickySettings_());
    }
  }

  /**
   * Sets the validity of |settingName| to |valid|. If the validity is changed,
   * fires a setting-valid-changed event.
   * @param settingName Name of the setting to set
   * @param valid Whether the setting value is currently valid.
   */
  setSettingValid(settingName: keyof Settings, valid: boolean) {
    const setting = this.getSetting(settingName);
    // Should not set the setting to invalid if it is not available, as there
    // is no way for the user to change the value in this case.
    if (!valid) {
      assert(setting.available, 'Setting is not available: ' + settingName);
    }
    const shouldFireEvent = valid !== setting.valid;
    this.set(`settings.${settingName}.valid`, valid);
    if (shouldFireEvent) {
      this.fire_('setting-valid-changed', valid);
    }
  }

  /**
   * Helper function that checks whether the duplex default value set by policy
   * is supported by a printing destination.
   * @param duplexPolicyDefault Duplex value policy default.
   * @param duplexShortEdgePolicyDefault DuplexShortEdge value policy default.
   * @param caps Capabilities of a printing destination.
   */
  private getDuplexPolicyDefaultValueAvailable_(
      duplexPolicyDefault: boolean|undefined,
      duplexShortEdgePolicyDefault: boolean|undefined): boolean {
    // `duplexShortEdgePolicyDefault` is undefined if the default mode is set to
    // "Simplex". `duplexPolicyDefault` is defined if and only if there is a
    // default duplex policy.
    if (duplexPolicyDefault === undefined) {
      return false;
    }

    let defaultPolicyDuplexType: DuplexType|null = null;
    if (duplexPolicyDefault === false) {
      defaultPolicyDuplexType = DuplexType.NO_DUPLEX;
    } else if (duplexShortEdgePolicyDefault === true) {
      defaultPolicyDuplexType = DuplexType.SHORT_EDGE;
    } else {
      defaultPolicyDuplexType = DuplexType.LONG_EDGE;
    }

    return this.destination.supportsDuplex(defaultPolicyDuplexType);
  }

  /**
   * Updates the availability of the settings sections and values of various
   * settings based on the destination capabilities.
   */
  private updateSettingsFromDestination_() {
    if (!this.destination || !this.settings) {
      return;
    }

    if (this.destination.capabilities === this.lastDestinationCapabilities_) {
      return;
    }

    this.lastDestinationCapabilities_ = this.destination.capabilities;

    this.updateSettingsAvailabilityFromDestination_();

    if (!this.destination.capabilities?.printer) {
      return;
    }

    this.updateSettingsValues_();
    this.applyPersistentCddDefaults_();
  }

  private updateSettingsAvailabilityFromDestination_() {
    const caps = this.destination.capabilities ?
        this.destination.capabilities.printer :
        null;
    this.setSettingPath_(
        'copies.available', this.destination.hasCopiesCapability);
    this.setSettingPath_('collate.available', !!caps && !!caps.collate);
    this.setSettingPath_(
        'color.available', this.destination.hasColorCapability);

    const capsHasDuplex = !!caps && !!caps.duplex && !!caps.duplex.option;
    const capsHasLongEdge = capsHasDuplex &&
        caps.duplex!.option.some(o => o.type === DuplexType.LONG_EDGE);
    const capsHasShortEdge = capsHasDuplex &&
        caps.duplex!.option.some(o => o.type === DuplexType.SHORT_EDGE);
    this.setSettingPath_(
        'duplexShortEdge.available', capsHasLongEdge && capsHasShortEdge);
    this.setSettingPath_(
        'duplex.available',
        (capsHasLongEdge || capsHasShortEdge) &&
            caps.duplex!.option.some(o => o.type === DuplexType.NO_DUPLEX));

    this.setSettingPath_(
        'vendorItems.available', !!caps && !!caps.vendor_capability);

    const pinSupported = !!caps && !!caps.pin && !!caps.pin.supported &&
        loadTimeData.getBoolean('isEnterpriseManaged');
    this.set('settings.pin.available', pinSupported);
    this.set('settings.pinValue.available', pinSupported);

    if (this.documentSettings) {
      this.updateSettingsAvailabilityFromDestinationAndDocumentSettings_();
    }
  }

  private updateSettingsAvailabilityFromDestinationAndDocumentSettings_() {
    const isSaveAsPDF = this.destination.type === PrinterType.PDF_PRINTER;
    const knownSizeToSaveAsPdf = isSaveAsPDF &&
        (!this.documentSettings.isModifiable ||
         this.documentSettings.allPagesHaveCustomSize);
    const scalingAvailable =
        !knownSizeToSaveAsPdf && !this.documentSettings.isFromArc;
    this.setSettingPath_('scaling.available', scalingAvailable);
    this.setSettingPath_(
        'scalingType.available',
        scalingAvailable && this.documentSettings.isModifiable);
    this.setSettingPath_(
        'scalingTypePdf.available',
        scalingAvailable && !this.documentSettings.isModifiable);
    const caps = this.destination && this.destination.capabilities ?
        this.destination.capabilities.printer :
        null;
    this.setSettingPath_(
        'mediaSize.available',
        !!caps && !!caps.media_size && !knownSizeToSaveAsPdf);
    this.setSettingPath_(
        'borderless.available', this.isBorderlessAvailable_(caps));
    this.setSettingPath_(
        'mediaType.available',
        loadTimeData.getBoolean('isBorderlessPrintingEnabled') && !!caps &&
            !!caps.media_type && !!caps.media_type.option &&
            caps.media_type.option.length > 1);
    this.setSettingPath_(
        'dpi.available',
        !this.documentSettings.isFromArc && !!caps && !!caps.dpi &&
            !!caps.dpi.option && caps.dpi.option.length > 1);
    this.setSettingPath_('layout.available', this.isLayoutAvailable_(caps));
    // `layout.unavailableValue` depends on whether the document supports
    // layout, and `documentSettings` (e.g. `allPagesHaveCustomOrientation` via
    // the `'page-layout-ready'` event) can be updated asynchronously after
    // destination capabilities have already been applied.
    if (loadTimeData.getBoolean(
            'isUsePageOrientationCapabilityInPrintPreviewEnabled')) {
      this.updateLayoutUnavailableValue_(caps);
    }
  }

  private updateSettingsAvailabilityFromDocumentSettings_() {
    if (!this.settings) {
      return;
    }

    this.setSettingPath_(
        'pagesPerSheet.available', !this.documentSettings.isFromArc);
    this.setSettingPath_(
        'margins.available',
        !this.documentSettings.isFromArc && this.documentSettings.isModifiable);
    this.setSettingPath_(
        'customMargins.available',
        !this.documentSettings.isFromArc && this.documentSettings.isModifiable);
    this.setSettingPath_(
        'cssBackground.available',
        !this.documentSettings.isFromArc && this.documentSettings.isModifiable);
    this.setSettingPath_(
        'selectionOnly.available',
        !this.documentSettings.isFromArc &&
            this.documentSettings.isModifiable &&
            this.documentSettings.hasSelection);
    this.setSettingPath_(
        'headerFooter.available',
        !this.documentSettings.isFromArc && this.isHeaderFooterAvailable_());
    this.setSettingPath_(
        'rasterize.available',
        !this.documentSettings.isFromArc && this.isRasterizeAvailable_());
    this.setSettingPath_(
        'otherOptions.available',
        this.settings.cssBackground.available ||
            this.settings.selectionOnly.available ||
            this.settings.headerFooter.available ||
            this.settings.rasterize.available);

    if (this.destination) {
      this.updateSettingsAvailabilityFromDestinationAndDocumentSettings_();
    }
  }

  private updateHeaderFooterAvailable_() {
    if (this.documentSettings === undefined) {
      return;
    }

    this.setSettingPath_(
        'headerFooter.available', this.isHeaderFooterAvailable_());
  }

  /**
   * @return Whether the header/footer setting should be available.
   */
  private isHeaderFooterAvailable_(): boolean {
    // Always unavailable for PDFs.
    if (!this.documentSettings.isModifiable) {
      return false;
    }

    // Always unavailable for small paper sizes.
    const microns = this.getSettingValue('layout') ?
        this.getSettingValue('mediaSize').width_microns :
        this.getSettingValue('mediaSize').height_microns;
    if (microns !== undefined && microns < MINIMUM_HEIGHT_MICRONS) {
      return false;
    }

    // Otherwise, availability depends on the margins.
    const marginsType = this.getSettingValue('margins');
    if (marginsType === MarginsType.NO_MARGINS) {
      return false;
    }

    if (marginsType === MarginsType.MINIMUM) {
      return true;
    }

    return !this.margins ||
        this.margins.get(CustomMarginsOrientation.TOP) > 0 ||
        this.margins.get(CustomMarginsOrientation.BOTTOM) > 0;
  }

  private updateRasterizeAvailable_() {
    // Need document settings to know if source is PDF.
    if (this.documentSettings === undefined) {
      return;
    }

    this.setSettingPath_('rasterize.available', this.isRasterizeAvailable_());
  }

  /**
   * @return Whether the rasterization setting should be available.
   */
  private isRasterizeAvailable_(): boolean {
    // Only a possibility for PDFs.  Always available for PDFs on Linux and
    // ChromeOS.  crbug.com/675798
    return !!this.documentSettings && !this.documentSettings.isModifiable;
  }

  private doesDocumentSupportLayout_(): boolean {
    return !!this.documentSettings &&
        (this.documentSettings.isModifiable ||
         this.documentSettings.isFromArc) &&
        !this.documentSettings.allPagesHaveCustomOrientation;
  }

  private isLayoutAvailable_(caps: CddCapabilities|null): boolean {
    if (!caps || !caps.page_orientation || !caps.page_orientation.option ||
        !this.doesDocumentSupportLayout_()) {
      return false;
    }
    let hasAutoOrPortraitOption = false;
    let hasLandscapeOption = false;
    caps.page_orientation.option.forEach(option => {
      hasAutoOrPortraitOption = hasAutoOrPortraitOption ||
          option.type === 'AUTO' || option.type === 'PORTRAIT';
      hasLandscapeOption = hasLandscapeOption || option.type === 'LANDSCAPE';
    });
    return hasLandscapeOption && hasAutoOrPortraitOption;
  }

  private updateLayoutUnavailableValue_(caps: CddCapabilities|null) {
    if (!this.settings.layout.available && this.doesDocumentSupportLayout_() &&
        caps?.page_orientation?.option?.length === 1) {
      this.setSettingPath_(
          'layout.unavailableValue',
          caps.page_orientation.option[0].type === 'LANDSCAPE');
    } else if (!this.settings.layout.available) {
      // If no layout capability is reported, or the document does not support
      // layout, assume portrait.
      this.setSettingPath_('layout.unavailableValue', false);
    }
  }

  /**
   * @return Whether the borderless setting should be available.
   */
  private isBorderlessAvailable_(caps: CddCapabilities|null): boolean {
    return loadTimeData.getBoolean('isBorderlessPrintingEnabled') && !!caps &&
        !!caps.media_size?.option?.find(o => {
          return o.has_borderless_variant;
        });
  }

  private updateSettingsValues_() {
    const caps = this.destination.capabilities ?
        this.destination.capabilities.printer :
        null;
    if (!caps) {
      return;
    }

    if (this.settings.mediaSize.available) {
      const defaultOption = caps.media_size!.option.find(o => !!o.is_default) ||
          caps.media_size!.option[0];
      let matchingOption = null;
      // If the setting does not have a valid value, the UI has just started so
      // do not try to get a matching value; just set the printer default in
      // case the user doesn't have sticky settings.
      if (this.settings.mediaSize.setFromUi) {
        const currentMediaSize = this.getSettingValue('mediaSize');
        if (currentMediaSize.width_microns !== undefined &&
            currentMediaSize.height_microns !== undefined) {
          matchingOption = this.destination.getMediaSize(
              currentMediaSize.width_microns, currentMediaSize.height_microns);
        }
      }
      this.setSetting('mediaSize', matchingOption || defaultOption, true);
    }

    if (this.settings.borderless.available) {
      this.setSetting(
          'borderless',
          this.settings.borderless.setFromUi &&
              this.getSettingValue('borderless'),
          true);
    }

    if (this.settings.mediaType.available) {
      const defaultOption = caps.media_type!.option.find(o => !!o.is_default) ||
          caps.media_type!.option[0];
      let matchingOption = null;
      if (this.settings.mediaType.setFromUi) {
        const currentVendorId = this.getSettingValue('mediaType').vendor_id;
        if (currentVendorId !== undefined) {
          matchingOption = this.destination.getMediaType(currentVendorId);
        }
      }
      this.setSetting('mediaType', matchingOption || defaultOption, true);
    } else if (
        caps.media_type && caps.media_type.option &&
        caps.media_type.option.length > 0) {
      const unavailableValue =
          caps.media_type.option.find(o => !!o.is_default) ||
          caps.media_type.option[0];
      this.setSettingPath_('mediaType.unavailableValue', unavailableValue);
    }

    if (this.settings.dpi.available) {
      const defaultOption =
          caps.dpi!.option.find(o => !!o.is_default) || caps.dpi!.option[0];
      let matchingOption = null;
      if (this.settings.dpi.setFromUi) {
        const currentDpi = this.getSettingValue('dpi');
        if (currentDpi.horizontal_dpi !== undefined &&
            currentDpi.vertical_dpi !== undefined) {
          matchingOption = this.destination.getDpi(
              currentDpi.horizontal_dpi, currentDpi.vertical_dpi);
        }
      }
      this.setSetting('dpi', matchingOption || defaultOption, true);
    } else if (caps.dpi && caps.dpi.option && caps.dpi.option.length > 0) {
      const unavailableValue =
          caps.dpi.option.find(o => !!o.is_default) || caps.dpi.option[0];
      this.setSettingPath_('dpi.unavailableValue', unavailableValue);
    }

    if (!this.settings.color.setFromUi && this.settings.color.available) {
      const defaultOption = this.destination.defaultColorOption;
      if (defaultOption) {
        this.setSetting(
            'color',
            !['STANDARD_MONOCHROME', 'CUSTOM_MONOCHROME'].includes(
                defaultOption.type!),
            true);
      }
    } else if (
        !this.settings.color.available && caps.color && caps.color.option &&
        caps.color.option.length > 0) {
      this.setSettingPath_(
          'color.unavailableValue',
          !['STANDARD_MONOCHROME', 'CUSTOM_MONOCHROME'].includes(
              caps.color.option[0].type!));
    } else if (!this.settings.color.available) {
      // if no color capability is reported, assume black and white.
      this.setSettingPath_('color.unavailableValue', false);
    }

    // Duplex policy is available on ChromeOS only. Therefore, we don't need to
    // check printing destinations' duplex availability on other platforms.
    const duplexPolicyDefaultValueAvailable =
        this.getDuplexPolicyDefaultValueAvailable_(
            this.getSetting('duplex').policyDefaultValue,
            this.getSetting('duplexShortEdge').policyDefaultValue);

    if (!this.settings.duplex.setFromUi && this.settings.duplex.available &&
        !duplexPolicyDefaultValueAvailable) {
      const defaultOption = caps.duplex!.option.find(o => !!o.is_default);
      if (defaultOption !== undefined) {
        const defaultOptionIsDuplex =
            defaultOption.type === DuplexType.SHORT_EDGE ||
            defaultOption.type === DuplexType.LONG_EDGE;
        this.setSetting('duplex', defaultOptionIsDuplex, true);
        if (defaultOptionIsDuplex) {
          this.setSetting(
              'duplexShortEdge', defaultOption.type === DuplexType.SHORT_EDGE,
              true);
        }

        if (!this.settings.duplexShortEdge.available) {
          // Duplex is available, so must have only one two sided printing
          // option. Set duplexShortEdge's unavailable value based on the
          // printer.
          this.setSettingPath_(
              'duplexShortEdge.unavailableValue',
              caps.duplex!.option.some(o => o.type === DuplexType.SHORT_EDGE));
        }
      }
    } else if (
        !this.settings.duplex.available && caps && caps.duplex &&
        caps.duplex.option) {
      // In this case, there must only be one option.
      const hasLongEdge =
          caps.duplex.option.some(o => o.type === DuplexType.LONG_EDGE);
      const hasShortEdge =
          caps.duplex.option.some(o => o.type === DuplexType.SHORT_EDGE);
      // If the only option available is long edge, the value should always be
      // true.
      this.setSettingPath_(
          'duplex.unavailableValue', hasLongEdge || hasShortEdge);
      this.setSettingPath_('duplexShortEdge.unavailableValue', hasShortEdge);
    } else if (!this.settings.duplex.available) {
      // If no duplex capability is reported, assume false.
      this.setSettingPath_('duplex.unavailableValue', false);
      this.setSettingPath_('duplexShortEdge.unavailableValue', false);
    }

    if (loadTimeData.getBoolean(
            'isUsePageOrientationCapabilityInPrintPreviewEnabled')) {
      if (!this.settings.layout.setFromUi && this.settings.layout.available &&
          caps.page_orientation?.option) {
        const defaultOption =
            caps.page_orientation.option.find(o => !!o.is_default) ||
            caps.page_orientation.option[0];
        if (defaultOption) {
          this.setSetting('layout', defaultOption.type === 'LANDSCAPE', true);
        }
      } else {
        this.updateLayoutUnavailableValue_(caps);
      }
    }

    if (this.settings.vendorItems.available) {
      const vendorSettings: Record<string, string|number|boolean> = {};
      for (const item of caps.vendor_capability!) {
        let defaultValue = null;
        if (item.type === 'SELECT' && item.select_cap &&
            item.select_cap.option) {
          const defaultOption =
              item.select_cap.option.find(o => !!o.is_default);
          defaultValue = defaultOption ? defaultOption.value : null;
        } else if (item.type === 'RANGE') {
          if (item.range_cap) {
            defaultValue = item.range_cap.default || null;
          }
        } else if (item.type === 'TYPED_VALUE') {
          if (item.typed_value_cap) {
            defaultValue = item.typed_value_cap.default || null;
          }
        }
        if (defaultValue !== null) {
          vendorSettings[item.id] = defaultValue;
        }
      }
      this.setSetting('vendorItems', vendorSettings, true);
    }
  }

  /**
   * Caches the sticky settings and sets up the recent destinations. Sticky
   * settings will be applied when destinaton capabilities have been retrieved.
   */
  setStickySettings(savedSettingsStr: string|null) {
    assert(!this.stickySettings_);

    if (!savedSettingsStr) {
      return;
    }

    let savedSettings;
    try {
      savedSettings = JSON.parse(savedSettingsStr) as SerializedSettings;
    } catch (e) {
      console.warn('Unable to parse state ' + e);
      return;  // use default values rather than updating.
    }

    if (savedSettings.version !== 2) {
      return;
    }

    if (savedSettings.marginsType === MarginsType.CUSTOM) {
      let valid = false;
      if (savedSettings.customMargins) {
        // Per crbug.com/40067498 and crbug.com/348806045, the C++ side expects
        // the custom margins values to be integers, so round them here.
        savedSettings.customMargins.marginTop =
            Math.round(savedSettings.customMargins.marginTop);
        savedSettings.customMargins.marginRight =
            Math.round(savedSettings.customMargins.marginRight);
        savedSettings.customMargins.marginBottom =
            Math.round(savedSettings.customMargins.marginBottom);
        savedSettings.customMargins.marginLeft =
            Math.round(savedSettings.customMargins.marginLeft);

        // The above fix is still insufficient to make the C++ side happy, so
        // do an additional sanity check here. See crbug.com/379053829.
        const isValidCustomMarginValue = (value: number) => value >= 0;
        valid =
            isValidCustomMarginValue(savedSettings.customMargins.marginTop) &&
            isValidCustomMarginValue(savedSettings.customMargins.marginRight) &&
            isValidCustomMarginValue(
                savedSettings.customMargins.marginBottom) &&
            isValidCustomMarginValue(savedSettings.customMargins.marginLeft);
      }

      if (!valid) {
        // If the sanity check above fails, then fall back to the default
        // margins type, so the C++ side does not encounter conflicting data.
        savedSettings.marginsType = MarginsType.DEFAULT;
        delete savedSettings.customMargins;
      }
    }

    let recentDestinations = savedSettings.recentDestinations || [];
    if (!Array.isArray(recentDestinations)) {
      recentDestinations = [recentDestinations];
    }

    // Remove unsupported privet and cloud printers from the sticky settings,
    // to free up these spots for supported printers.
    const unsupportedOrigins: DestinationOrigin[] = [
      DestinationOrigin.COOKIES,
      DestinationOrigin.DEVICE,
      DestinationOrigin.PRIVET,
    ];
    recentDestinations = recentDestinations.filter((d: RecentDestination) => {
      return !unsupportedOrigins.includes(d.origin);
    });

    // Initialize recent destinations early so that the destination store can
    // start trying to fetch them.
    this.setSetting('recentDestinations', recentDestinations);
    savedSettings.recentDestinations = recentDestinations;

    this.stickySettings_ = savedSettings;
  }

  /**
   * Helper function for configurePolicySetting_(). Sets value and managed flag
   * for given setting.
   * @param settingName Name of the setting being applied.
   * @param value Value of the setting provided via policy.
   * @param managed Flag showing whether value of setting is managed.
   * @param applyOnDestinationUpdate Flag showing whether policy
   *     should be applied on every destination update.
   */
  private setPolicySetting_(
      settingName: string, value: unknown, managed: boolean,
      applyOnDestinationUpdate: boolean) {
    if (!this.policySettings_) {
      this.policySettings_ = {};
    }
    (this.policySettings_ as {[key: string]: PolicyEntry})[settingName] = {
      value: value,
      managed: managed,
      applyOnDestinationUpdate: applyOnDestinationUpdate,
    };
  }

  /**
   * Helper function for setPolicySettings(). Calculates value and managed flag
   * of the setting according to allowed and default modes.
   */
  private configurePolicySetting_(
      settingName: string, allowedMode: unknown, defaultMode: unknown) {
    switch (settingName) {
      case 'headerFooter': {
        const value = allowedMode !== undefined ? allowedMode : defaultMode;
        if (value !== undefined) {
          this.setPolicySetting_(
              settingName, value, allowedMode !== undefined,
              /*applyOnDestinationUpdate=*/ false);
        }
        break;
      }
      case 'cssBackground': {
        const value = allowedMode ? allowedMode : defaultMode;
        if (value !== undefined) {
          this.setPolicySetting_(
              settingName, value === BackgroundGraphicsModeRestriction.ENABLED,
              !!allowedMode, /*applyOnDestinationUpdate=*/ false);
        }
        break;
      }
      case 'mediaSize': {
        if (defaultMode !== undefined) {
          this.setPolicySetting_(
              settingName, defaultMode, /*managed=*/ false,
              /*applyOnDestinationUpdate=*/ true);
        }
        break;
      }
      case 'color': {
        const value = allowedMode ? allowedMode : defaultMode;
        if (value !== undefined) {
          this.setPolicySetting_(
              settingName, value, !!allowedMode,
              /*applyOnDestinationUpdate=*/ false);
        }
        break;
      }
      case 'duplex': {
        const value = getDuplexDefaultValue(
            allowedMode as DuplexModeRestriction | undefined,
            defaultMode as DuplexModeRestriction | undefined);
        if (value !== undefined) {
          this.setPolicySetting_(
              settingName, value, !!allowedMode,
              /*applyOnDestinationUpdate=*/ false);
        }
        break;
      }
      case 'pin': {
        const value = allowedMode ? allowedMode : defaultMode;
        if (value !== undefined) {
          this.setPolicySetting_(
              settingName, value, !!allowedMode,
              /*applyOnDestinationUpdate=*/ false);
        }
        break;
      }
      case 'printPdfAsImage': {
        if (defaultMode !== undefined) {
          this.setPolicySetting_(
              settingName, defaultMode, /*managed=*/ false,
              /*applyOnDestinationUpdate=*/ false);
        }
        break;
      }
      default:
        break;
    }
  }

  /**
   * Sets settings in accordance to policies from native code, and prevents
   * those settings from being changed via other means.
   */
  setPolicySettings(policies: Policies|undefined) {
    if (policies === undefined) {
      return;
    }
    const policiesObject = policies as {[key: string]: PolicyObjectEntry};
    ['headerFooter', 'cssBackground', 'mediaSize'].forEach(settingName => {
      if (!policiesObject[settingName]) {
        return;
      }
      const defaultMode = policiesObject[settingName].defaultMode;
      const allowedMode = policiesObject[settingName].allowedMode;
      this.configurePolicySetting_(settingName, allowedMode, defaultMode);
    });
    if (policiesObject['sheets'] &&
        policiesObject['sheets'].value !== undefined) {
      if (!this.policySettings_) {
        this.policySettings_ = {};
      }
      this.policySettings_['sheets'] = {
        value: policiesObject['sheets'].value,
        applyOnDestinationUpdate: false,
        managed: true,
      };
    }
    ['color', 'duplex', 'pin'].forEach(settingName => {
      if (!policiesObject[settingName]) {
        return;
      }
      const defaultMode = policiesObject[settingName].defaultMode;
      const allowedMode = policiesObject[settingName].allowedMode;
      this.configurePolicySetting_(settingName, allowedMode, defaultMode);
    });
    if (policies['printPdfAsImage']) {
      if (!this.policySettings_) {
        this.policySettings_ = {};
      }
      const defaultMode = policies['printPdfAsImage'].defaultMode;
      this.configurePolicySetting_(
          'printPdfAsImage', /*allowedMode=*/ undefined, defaultMode);
    }
  }

  applyStickySettings() {
    if (this.stickySettings_) {
      STICKY_SETTING_NAMES.forEach(settingName => {
        const setting = this.get(settingName, this.settings) as Setting;
        const value =
            setting.key ? this.stickySettings_![setting.key] : undefined;
        if (value !== undefined) {
          if (settingName === 'scalingTypePdf') {
            // If the flag "alignPdfDefaultPrintSettingsWithHTML" is off,
            // hide the `ACTUAL_SIZE` option, and show the `DEFAULT` option
            // instead.
            if (!loadTimeData.getBoolean(
                    'alignPdfDefaultPrintSettingsWithHTML') &&
                value === ScalingType.ACTUAL_SIZE) {
              this.setSetting(settingName, ScalingType.DEFAULT);
              return;
            }
          }
          this.setSetting(
              settingName, value as Settings[typeof settingName]['value']);
        } else {
          this.applyScalingStickySettings_(settingName);
        }
      });
    }
    this.applyPersistentCddDefaults_();
    this.applyPolicySettings_();
    this.initialized_ = true;
    this.updateManaged_();
    this.stickySettings_ = null;
    this.fire_('sticky-setting-changed', this.getStickySettings_());
  }

  /**
   * Helper function for applyStickySettings(). Checks if the setting
   * is a scaling setting and applies by applying the old types
   * that rely on 'fitToPage' and 'customScaling'.
   * @param settingName Name of the setting being applied.
   */
  private applyScalingStickySettings_(settingName: string) {
    // TODO(dhoss): Remove checks for 'customScaling' and 'fitToPage'
    if (settingName === 'scalingType' &&
        'customScaling' in this.stickySettings_!) {
      const isCustom = this.stickySettings_['customScaling'];
      const scalingType = isCustom ? ScalingType.CUSTOM : ScalingType.DEFAULT;
      this.setSetting(settingName, scalingType);
    } else if (settingName === 'scalingTypePdf') {
      if ('isFitToPageEnabled' in this.stickySettings_!) {
        const isFitToPage = this.stickySettings_['isFitToPageEnabled'];
        const scalingTypePdf = isFitToPage ?
            ScalingType.FIT_TO_PAGE :
            this.getSetting('scalingType').value;
        this.setSetting(settingName, scalingTypePdf);
      } else if (this.getSetting('scalingType').value === ScalingType.CUSTOM) {
        // In the event that 'isFitToPageEnabled' was not in the sticky
        // settings, and 'scalingType' has been set to custom, we want
        // 'scalingTypePdf' to match.
        this.setSetting(settingName, ScalingType.CUSTOM);
      }
    }
  }

  private applyPolicySettings_() {
    if (this.policySettings_) {
      for (const [settingName, policy] of Object.entries(
               this.policySettings_)) {
        const policyEntry = policy as PolicyEntry;
        if (settingName === 'sheets') {
          this.maxSheets = policyEntry.value as number;
          continue;
        }
        if (settingName === 'color') {
          this.set(
              'settings.color.value',
              policyEntry.value === ColorModeRestriction.COLOR);
          this.set('settings.color.setByGlobalPolicy', policyEntry.managed);
          continue;
        }
        if (settingName === 'duplex') {
          const isDuplex =
              (policyEntry.value === DuplexModeRestriction.SHORT_EDGE ||
               policyEntry.value === DuplexModeRestriction.LONG_EDGE ||
               policyEntry.value === DuplexModeRestriction.DUPLEX);

          this.set('settings.duplex.value', isDuplex);
          this.set('settings.duplex.policyDefaultValue', isDuplex);

          if (policyEntry.value === DuplexModeRestriction.SHORT_EDGE ||
              policyEntry.value === DuplexModeRestriction.LONG_EDGE) {
            this.set(
                'settings.duplexShortEdge.value',
                policyEntry.value === DuplexModeRestriction.SHORT_EDGE);
            this.set(
                'settings.duplexShortEdge.policyDefaultValue',
                policyEntry.value === DuplexModeRestriction.SHORT_EDGE);
          }

          this.set('settings.duplex.setByGlobalPolicy', policyEntry.managed);
          // Duplex mode is never set by policy
          this.set('settings.duplexShortEdge.setByGlobalPolicy', false);
          continue;
        }
        if (settingName === 'pin') {
          if (policyEntry.value === PinModeRestriction.NO_PIN &&
              policyEntry.managed) {
            this.set('settings.pin.available', false);
            this.set('settings.pinValue.available', false);
          } else {
            this.set(
                'settings.pin.value',
                policyEntry.value === PinModeRestriction.PIN);
          }
          this.set('settings.pin.setByGlobalPolicy', policyEntry.managed);
          continue;
        }
        if (settingName === 'printPdfAsImage') {
          if (policyEntry.value) {
            this.setSetting('rasterize', policyEntry.value as boolean, true);
          }
          continue;
        }
        if (policyEntry.value !== undefined &&
            !policyEntry.applyOnDestinationUpdate) {
          this.setSetting(
              settingName as keyof Settings, policyEntry.value, true);
          if (policyEntry.managed) {
            this.set(`settings.${settingName}.setByGlobalPolicy`, true);
          }
        }
      }
    }
  }

  /**
   * If the setting has a default value specified in the CDD capabilities and
   * the attribute `reset_to_default` is true, this method will return the
   * default value for the setting; otherwise it will return null.
   */
  private getResetValue_(capability: CapabilityWithReset): (object|null) {
    if (!capability.reset_to_default) {
      return null;
    }
    const cddDefault = capability.option.find(o => !!o.is_default);
    if (!cddDefault) {
      return null;
    }
    return cddDefault;
  }

  /**
   * For PrinterProvider printers, it's possible to specify for a setting to
   * always reset to the default value using the `reset_to_default` attribute.
   * If `reset_to_default` is true and a default value for the
   * setting is specified, this method will reset the setting
   * value to the default value.
   */
  private applyPersistentCddDefaults_() {
    if (!this.destination || !this.destination.isExtension) {
      return;
    }

    const caps = this.destination && this.destination.capabilities ?
        this.destination.capabilities.printer :
        null;
    if (!caps) {
      return;
    }

    if (this.settings.mediaSize.available) {
      const cddDefault = this.getResetValue_(caps['media_size']!);
      if (cddDefault) {
        this.set('settings.mediaSize.value', cddDefault);
      }
    }

    if (this.settings.mediaType.available) {
      assert(loadTimeData.getBoolean('isBorderlessPrintingEnabled'));
      const cddDefault = this.getResetValue_(caps['media_type']!);
      if (cddDefault) {
        this.set('settings.mediaType.value', cddDefault);
      }
    }

    if (this.settings.color.available) {
      const cddDefault = this.getResetValue_(caps['color']!) as ColorOption;
      if (cddDefault) {
        this.set(
            'settings.color.value',
            !['STANDARD_MONOCHROME', 'CUSTOM_MONOCHROME'].includes(
                cddDefault.type!));
      }
    }

    if (this.settings.duplex.available) {
      const cddDefault = this.getResetValue_(caps['duplex']!) as DuplexOption;
      if (cddDefault) {
        this.set(
            'settings.duplex.value',
            cddDefault.type === DuplexType.LONG_EDGE ||
                cddDefault.type === DuplexType.SHORT_EDGE);
        if (!this.settings.duplexShortEdge.available) {
          this.set(
              'settings.duplexShortEdge.value',
              cddDefault.type === DuplexType.SHORT_EDGE);
        }
      }
    }

    if (this.settings.dpi.available) {
      const cddDefault = this.getResetValue_(caps['dpi']!);
      if (cddDefault) {
        this.set('settings.dpi.value', cddDefault);
      }
    }
  }

  /**
   * Applies per-printer job options to a given printer.
   *
   * The default values override all the other option values sources (including
   * values specified by the user).
   */
  private applyDestinationManagedJobOptionsDefaults_() {
    const managedPrintOptions = this.destination.managedPrintOptions;
    if (!managedPrintOptions) {
      return;
    }

    if (!this.settings.mediaSize.setFromUi &&
        managedPrintOptions.mediaSize?.defaultValue) {
      const mediaSize = this.destination.getMediaSize(
          managedPrintOptions.mediaSize.defaultValue.width,
          managedPrintOptions.mediaSize.defaultValue.height);
      if (mediaSize) {
        this.setSetting('mediaSize', mediaSize, /*noSticky=*/ true);
      }
    }

    if (!this.settings.mediaType.setFromUi &&
        managedPrintOptions.mediaType?.defaultValue) {
      const mediaType = this.destination.getMediaType(
          managedPrintOptions.mediaType.defaultValue);
      if (mediaType) {
        this.setSetting('mediaType', mediaType, /*noSticky=*/ true);
      }
    }

    if (!this.settings.duplex.setFromUi &&
        !this.settings.duplexShortEdge.setFromUi &&
        managedPrintOptions.duplex?.defaultValue) {
      const cddDuplex = managedPrintOptionsDuplexToCdd(
          managedPrintOptions.duplex.defaultValue);
      if (cddDuplex && this.destination.supportsDuplex(cddDuplex)) {
        switch (cddDuplex) {
          case DuplexType.NO_DUPLEX: {
            this.setSetting('duplex', /*value=*/ false, /*noSticky=*/ true);
            break;
          }
          case DuplexType.LONG_EDGE: {
            this.setSetting('duplex', /*value=*/ true, /*noSticky=*/ true);
            this.setSetting(
                'duplexShortEdge', /*value=*/ false, /*noSticky=*/ true);
            break;
          }
          case DuplexType.SHORT_EDGE: {
            this.setSetting('duplex', /*value=*/ true, /*noSticky=*/ true);
            this.setSetting(
                'duplexShortEdge', /*value=*/ true, /*noSticky=*/ true);
            break;
          }
          default:
            assertNotReachedCase(cddDuplex);
        }
      }
    }

    if (!this.settings.color.setFromUi &&
        managedPrintOptions.color?.defaultValue !== undefined &&
        this.destination.getColor(managedPrintOptions.color.defaultValue)) {
      this.setSetting(
          'color', managedPrintOptions.color.defaultValue, /*noSticky=*/ true);
    }

    if (!this.settings.dpi.setFromUi && managedPrintOptions.dpi?.defaultValue) {
      const dpi = this.destination.getDpi(
          managedPrintOptions.dpi.defaultValue.horizontal,
          managedPrintOptions.dpi.defaultValue.vertical);
      if (dpi) {
        this.setSetting('dpi', dpi, /*noSticky=*/ true);
      }
    }

    // "vendorItems" are treated as a single entity, so there's no way to check
    // or modify "setFromUi" flag for a single advanced setting. For native
    // printers all the advanced settings are known beforehand, so ideally these
    // setting should instead be treated separately.
    if (!this.settings.vendorItems.setFromUi &&
        managedPrintOptions.quality?.defaultValue &&
        this.destination.capabilities?.printer.vendor_capability) {
      // Match quality enum values to the registered IPP values.
      const qualityIppValue = managedPrintOptionsQualityToIpp(
          managedPrintOptions.quality.defaultValue);
      const printQualityCapability =
          this.destination.capabilities.printer.vendor_capability.find(o => {
            return o.id === IPP_PRINT_QUALITY;
          });
      const hasCorrespondingQualityOption =
          printQualityCapability?.select_cap?.option?.find(o => {
            return o.value === qualityIppValue;
          });
      if (qualityIppValue && hasCorrespondingQualityOption) {
        const advancedSettings = this.getSettingValue('vendorItems');
        advancedSettings[IPP_PRINT_QUALITY] = qualityIppValue;
        this.setSetting('vendorItems', advancedSettings, /*noSticky=*/ true);
      }
    }

    // Policy should have no effect if rasterize is not available (i.e. there's
    // only one value for the "Print as Image" setting).
    if (this.settings.rasterize.available &&
        managedPrintOptions.printAsImage?.defaultValue !== undefined) {
      this.setSetting(
          'rasterize', managedPrintOptions.printAsImage.defaultValue,
          /*noSticky=*/ true);
    }

    if (!this.settings.layout.setFromUi &&
        managedPrintOptions.layout?.defaultValue) {
      const cddPageOrientation = managedPrintOptionsLayoutToCdd(
          managedPrintOptions.layout.defaultValue);
      if (cddPageOrientation &&
          this.destination.supportsPageOrientation(cddPageOrientation)) {
        this.setSetting(
            'layout', cddPageOrientation === 'LANDSCAPE',
            /*noSticky=*/ true);
      }
    }
  }

  /**
   * Updates `setByDestinationPolicy` property for all the settings.
   *
   * Only settings that are supported by the per-printer job options policy are
   * present here, for other settings this property is not used anyway.
   */
  private updateSetByDestinationPolicyProperties_() {
    const allowedManagedPrintOptionsApplied =
        this.destination.allowedManagedPrintOptionsApplied;
    const capabilities = this.destination.capabilities;

    this.set(
        'settings.mediaSize.setByDestinationPolicy',
        allowedManagedPrintOptionsApplied?.mediaSize &&
            capabilities?.printer.media_size?.option.length === 1);

    this.set(
        'settings.mediaType.setByDestinationPolicy',
        allowedManagedPrintOptionsApplied?.mediaType &&
            capabilities?.printer.media_type?.option.length === 1);

    if (allowedManagedPrintOptionsApplied?.duplex) {
      const oneSidedModeSupported =
          this.destination.supportsDuplex(DuplexType.NO_DUPLEX);
      const atLeastOneDuplexModeSupported =
          this.destination.supportsDuplex(DuplexType.LONG_EDGE)
          || this.destination.supportsDuplex(DuplexType.SHORT_EDGE);
      const bothDuplexModesSupported =
          this.destination.supportsDuplex(DuplexType.LONG_EDGE)
          && this.destination.supportsDuplex(DuplexType.SHORT_EDGE);
      // Disable the checkbox that switches between one-sided and duplex
      // printing if either of those modes are not available.
      this.set('settings.duplex.setByDestinationPolicy',
          !oneSidedModeSupported || !atLeastOneDuplexModeSupported);
      // Disable the select menu that switches between "Flip on short edge" and
      // "Flip on long edge" duplex modes if either of those modes are not
      // available.
      this.set('settings.duplexShortEdge.setByDestinationPolicy',
          !bothDuplexModesSupported);
    } else {
      this.set('settings.duplex.setByDestinationPolicy', false);
      this.set('settings.duplexShortEdge.setByDestinationPolicy', false);
    }

    this.set(
        'settings.color.setByDestinationPolicy',
        allowedManagedPrintOptionsApplied?.color &&
            capabilities?.printer.color?.option.length === 1);

    this.set(
        'settings.dpi.setByDestinationPolicy',
        allowedManagedPrintOptionsApplied?.dpi &&
            capabilities?.printer.dpi?.option.length === 1);

    this.set(
        'settings.layout.setByDestinationPolicy',
        allowedManagedPrintOptionsApplied?.layout &&
            capabilities?.printer.page_orientation?.option.length === 1);
  }

  /**
   * Restricts settings and applies defaults as defined by policy applicable to
   * current destination.
   */
  applyDestinationSpecificPolicies() {
    if (this.settings.mediaSize.available && this.policySettings_) {
      const mediaSizePolicy = this.policySettings_['mediaSize'] &&
          this.policySettings_['mediaSize'].value;
      if (mediaSizePolicy !== undefined) {
        const matchingOption = this.destination.getMediaSize(
            mediaSizePolicy.width, mediaSizePolicy.height);
        if (matchingOption !== undefined) {
          this.set('settings.mediaSize.value', matchingOption);
        }
      }
    }

    this.applyDestinationManagedJobOptionsDefaults_();
    this.updateSetByDestinationPolicyProperties_();
    this.updateManaged_();
  }

  private updateManaged_() {
    let managedSettings: Array<keyof Settings> =
        ['cssBackground', 'headerFooter'];
    managedSettings =
        managedSettings.concat(['color', 'duplex', 'duplexShortEdge', 'pin']);
    this.settingsManaged = managedSettings.some(settingName => {
      const setting = this.getSetting(settingName);
      return setting.available && setting.setByGlobalPolicy;
    });

    if (this.destination) {
      this.settingsManaged = this.settingsManaged ||
          this.destination.allowedManagedPrintOptionsAppliedForAnySetting();
    }
  }

  initialized(): boolean {
    return this.initialized_;
  }

  private getStickySettings_(): string {
    const serialization: Record<string, unknown> = {};
    serialization['version'] = 2;

    STICKY_SETTING_NAMES.forEach(settingName => {
      const setting = this.get(settingName, this.settings);
      if (setting.setFromUi) {
        serialization[setting.key] = setting.value;
      }
    });

    return JSON.stringify(serialization);
  }

  private getDuplexMode_(): DuplexMode {
    if (!this.getSettingValue('duplex')) {
      return DuplexMode.SIMPLEX;
    }

    return this.getSettingValue('duplexShortEdge') ? DuplexMode.SHORT_EDGE :
                                                     DuplexMode.LONG_EDGE;
  }

  private getCddDuplexType_(): DuplexType {
    if (!this.getSettingValue('duplex')) {
      return DuplexType.NO_DUPLEX;
    }

    return this.getSettingValue('duplexShortEdge') ? DuplexType.SHORT_EDGE :
                                                     DuplexType.LONG_EDGE;
  }

  /**
   * Creates a string that represents a print ticket.
   * @param destination Destination to print to.
   * @param openPdfInPreview Whether this print request is to open
   *     the PDF in Preview app (Mac only).
   * @param showSystemDialog Whether this print request is to show
   *     the system dialog.
   * @return Serialized print ticket.
   */
  createPrintTicket(
      destination: Destination, openPdfInPreview: boolean,
      showSystemDialog: boolean): string {
    const dpi = this.getSettingValue('dpi') as DpiOption;
    const scalingSettingKey = this.getSetting('scalingTypePdf').available ?
        'scalingTypePdf' :
        'scalingType';
    const ticket: PrintTicket = {
      mediaSize: this.getSettingValue('mediaSize') as MediaSizeValue,
      borderless: loadTimeData.getBoolean('isBorderlessPrintingEnabled') &&
          this.getSettingValue('mediaSize')?.has_borderless_variant &&
          this.getSettingValue('borderless'),
      mediaType: this.getSettingValue('mediaType')?.vendor_id,
      pageCount: this.getSettingValue('pages').length,
      landscape: this.getSettingValue('layout'),
      color: destination.getNativeColorModel(this.getSettingValue('color')),
      headerFooterEnabled: false,  // only used in print preview
      marginsType: this.getSettingValue('margins'),
      duplex: this.getDuplexMode_(),
      copies: this.getSettingValue('copies'),
      collate: this.getSettingValue('collate'),
      shouldPrintBackgrounds: this.getSettingValue('cssBackground'),
      shouldPrintSelectionOnly: false,  // only used in print preview
      previewModifiable: this.documentSettings.isModifiable,
      printerType: destination.type,
      rasterizePDF: this.getSettingValue('rasterize'),
      scaleFactor:
          this.getSettingValue(scalingSettingKey) === ScalingType.CUSTOM ?
          parseInt(this.getSettingValue('scaling'), 10) :
          100,
      scalingType: this.getSettingValue(scalingSettingKey),
      pagesPerSheet: this.getSettingValue('pagesPerSheet'),
      dpiHorizontal: (dpi && 'horizontal_dpi' in dpi) ? dpi.horizontal_dpi : 0,
      dpiVertical: (dpi && 'vertical_dpi' in dpi) ? dpi.vertical_dpi : 0,
      dpiDefault: (dpi && 'is_default' in dpi) ? dpi.is_default! : false,
      deviceName: destination.id,
      pageWidth: this.pageSize.width,
      pageHeight: this.pageSize.height,
      showSystemDialog: showSystemDialog,
      printToGoogleDrive:
          destination.id === GooglePromotedDestinationId.SAVE_TO_DRIVE_CROS,
      printerManuallySelected: destination.printerManuallySelected,
    };

    if (openPdfInPreview) {
      ticket['openPDFInPreview'] = openPdfInPreview;
    }

    if (this.getSettingValue('margins') === MarginsType.CUSTOM) {
      ticket['marginsCustom'] =
          this.getSettingValue('customMargins') as MarginsSetting;
    }

    if (destination.isExtension) {
      // TODO(rbpotter): Get local and PDF printers to use the same ticket and
      // send only this ticket instead of nesting it in a larger ticket.
      ticket['ticket'] = this.createCloudJobTicket(destination);
      ticket['capabilities'] = JSON.stringify(destination.capabilities);
    }

    if (this.getSettingValue('pin')) {
      ticket['pinValue'] = this.getSettingValue('pinValue');
    }
    if (destination.origin === DestinationOrigin.CROS) {
      ticket['advancedSettings'] = this.getSettingValue('vendorItems');
      ticket['printerStatusReason'] =
          destination.printerStatusReason || PrinterStatusReason.UNKNOWN_REASON;
    }

    return JSON.stringify(ticket);
  }

  /**
   * Creates an object that represents a Google Cloud Print print ticket.
   * @param destination Destination to print to.
   * @return Google Cloud Print print ticket.
   */
  createCloudJobTicket(destination: Destination): string {
    assert(
        destination.isExtension,
        'Trying to create a Google Cloud Print print ticket for a local ' +
            ' non-extension destination');
    assert(
        destination.capabilities,
        'Trying to create a Google Cloud Print print ticket for a ' +
            'destination with no print capabilities');

    // Create CJT (Cloud Job Ticket)
    const cjt: CloudJobTicket = {version: '1.0', print: {}};
    if (this.settings.collate.available) {
      cjt.print.collate = {collate: this.settings.collate.value};
    }
    if (this.settings.color.available) {
      const selectedOption = destination.getColor(this.settings.color.value);
      if (!selectedOption) {
        console.warn('Could not find correct color option');
      } else {
        cjt.print.color = {type: selectedOption.type};
        if (selectedOption.hasOwnProperty('vendor_id')) {
          cjt.print.color.vendor_id = selectedOption.vendor_id;
        }
      }
    } else {
      // Always try setting the color in the print ticket, otherwise a
      // reasonable reader of the ticket will have to do more work, or process
      // the ticket sub-optimally, in order to safely handle the lack of a
      // color ticket item.
      const defaultOption = destination.defaultColorOption;
      if (defaultOption) {
        cjt.print.color = {type: defaultOption.type};
        if (defaultOption.hasOwnProperty('vendor_id')) {
          cjt.print.color.vendor_id = defaultOption.vendor_id;
        }
      }
    }
    if (this.settings.copies.available) {
      cjt.print.copies = {copies: this.getSettingValue('copies')};
    }
    if (this.settings.duplex.available) {
      cjt.print.duplex = {
        type: this.getCddDuplexType_(),
      };
    }
    if (this.settings.mediaSize.available) {
      const mediaValue = this.settings.mediaSize.value;
      cjt.print.media_size = {
        width_microns: mediaValue.width_microns,
        height_microns: mediaValue.height_microns,
        is_continuous_feed: mediaValue.is_continuous_feed,
        vendor_id: mediaValue.vendor_id,
      };
    }
    if (!this.settings.layout.available) {
      // In this case "orientation" option is hidden from user, so user can't
      // adjust it for page content, see Landscape.isCapabilityAvailable().
      // We can improve results if we set AUTO here.
      const capability = destination.capabilities.printer ?
          destination.capabilities.printer.page_orientation :
          null;
      if (capability && capability.option &&
          capability.option.some(option => option.type === 'AUTO')) {
        cjt.print.page_orientation = {type: 'AUTO'};
      }
    } else {
      cjt.print.page_orientation = {
        type: this.settings.layout.value ? 'LANDSCAPE' : 'PORTRAIT',
      };
    }
    if (this.settings.dpi.available) {
      const dpiValue = this.settings.dpi.value;
      cjt.print.dpi = {
        horizontal_dpi: dpiValue.horizontal_dpi,
        vertical_dpi: dpiValue.vertical_dpi,
        vendor_id: dpiValue.vendor_id,
      };
    }
    if (this.settings.vendorItems.available) {
      const items = this.settings.vendorItems.value;
      cjt.print.vendor_ticket_item = [];
      for (const itemId in items) {
        if (items.hasOwnProperty(itemId)) {
          cjt.print.vendor_ticket_item.push({id: itemId, value: items[itemId]});
        }
      }
    }
    return JSON.stringify(cjt);
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'print-preview-model': PrintPreviewModelElement;
  }
}

customElements.define(PrintPreviewModelElement.is, PrintPreviewModelElement);
