// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {Url} from '//resources/mojo/url/mojom/url.mojom-webui.js';

/**
 * Supported file types from the Google Picker.
 */
export enum DriveFileType {
  DOCUMENT = 'document',
  FILE = 'file',
  PHOTO = 'photo',
  VIDEO = 'video',
}

/**
 * The base URL used for manually fetching thumbnails from Google Drive.
 */
export const DRIVE_THUMBNAIL_BASE_URL: string =
    'https://drive.google.com/thumbnail';

/**
 * The size parameter ('sz') specifies the requested thumbnail dimensions.
 * 'w320' requests a thumbnail with a width of 320 pixels.
 */
export const DRIVE_THUMBNAIL_SIZE_PARAM: string = 'sz=w320';

/**
 * The prefix for the ID parameter used to fetch a specific file's thumbnail.
 */
export const DRIVE_THUMBNAIL_ID_PARAM_PREFIX: string = '&id=';

/**
 * Sanitized file metadata. Matches the DriveFile struct in Mojom.
 */
export interface SanitizedDriveFile {
  id: string;
  mimeType: string;
  name: string;
  type: string;
  sizeBytes: bigint;
  resourceKey: string|null;
  thumbnailUrl: Url|null;
  iconUrl: Url|null;
  videoDurationSec: number|null;
}

/**
 * Potential errors during sanitization. Matches DrivePickerError in Mojom.
 */
export enum SanitizationError {
  INVALID_FILE_ID = 0,
  INVALID_FILE_METADATA = 1,
  UNSUPPORTED_FILE_TYPE = 2,
  INVALID_FILE_SIZE = 3,
}

/**
 * Logic for sanitizing 3P Google Picker responses.
 */
export class DrivePickerSanitizer {
  /**
   * Sanitizes a single document object from the picker response.
   * Returns the SanitizedDriveFile if valid, otherwise throws a
   * SanitizationError.
   */
  static sanitizeDocument(
      doc: Record<string, unknown>, pickerKeys: {
        ID: string,
        MIME_TYPE: string,
        NAME: string,
        TYPE: string,
        SIZE_BYTES: string,
        RESOURCE_KEY: string,
        ICON_URL: string,
        DURATION: string,
      },
      thumbnailUrl: string|null,
      allowedTypes: Set<string>): SanitizedDriveFile {
    const id = doc[pickerKeys.ID];
    const mimeType = doc[pickerKeys.MIME_TYPE];
    const name = doc[pickerKeys.NAME];
    const type = doc[pickerKeys.TYPE];
    const sizeBytes = doc[pickerKeys.SIZE_BYTES];
    const resourceKey = doc[pickerKeys.RESOURCE_KEY];
    const iconUrl = doc[pickerKeys.ICON_URL];
    const rawDuration = doc[pickerKeys.DURATION];

    if (!this.isValidId(id)) {
      throw new Error(String(SanitizationError.INVALID_FILE_ID));
    }

    if (typeof mimeType !== 'string' || typeof name !== 'string') {
      throw new Error(String(SanitizationError.INVALID_FILE_METADATA));
    }

    // LINT.IfChange(SanitizeDriveFileName)
    // Strip invisible/non-printing Unicode categories: controls (Cc), format
    // characters (Cf), line/paragraph breaks (Zl, Zp), and default-ignorable
    // code points (UAX #44; covers zero-width chars, BiDi controls, tags, and
    // variation selectors). Uses standard ICU-backed property escapes matching
    // `IsInvisibleCodePoint` and `u_isUWhiteSpace` in
    // `chrome/browser/ui/views/drive_picker_host/drive_picker_sanitizer.cc`.
    const sanitizedName = name.replace(
        /[\p{Cc}\p{Cf}\p{Zl}\p{Zp}\p{Default_Ignorable_Code_Point}]/gu, '');
    if (!/[^\p{White_Space}]/u.test(sanitizedName)) {
      throw new Error(String(SanitizationError.INVALID_FILE_METADATA));
    }
    // LINT.ThenChange(//chrome/browser/ui/views/drive_picker_host/drive_picker_sanitizer.cc:SanitizeDriveFileName)

    if (typeof type !== 'string' || !allowedTypes.has(type)) {
      throw new Error(String(SanitizationError.UNSUPPORTED_FILE_TYPE));
    }

    if ((typeof sizeBytes !== 'number' && typeof sizeBytes !== 'string') ||
        Number(sizeBytes) < 0) {
      throw new Error(String(SanitizationError.INVALID_FILE_SIZE));
    }

    let sizeBytesBigInt: bigint;
    try {
      sizeBytesBigInt = BigInt(sizeBytes);
    } catch (e) {
      throw new Error(String(SanitizationError.INVALID_FILE_SIZE));
    }

    return {
      id,
      mimeType: mimeType,
      name: sanitizedName,
      type,
      sizeBytes: sizeBytesBigInt,
      resourceKey: this.isValidId(resourceKey) ? resourceKey : null,
      thumbnailUrl:
          (type === DriveFileType.PHOTO || type === DriveFileType.VIDEO) ?
          this.sanitizeThumbnailUrl(thumbnailUrl) :
          null,
      iconUrl: this.sanitizeIconUrl(iconUrl),
      videoDurationSec: typeof rawDuration === 'number' &&
              Number.isFinite(rawDuration) && rawDuration >= 0 ?
          rawDuration :
          null,
    };
  }

  /**
   * Validates that an ID or Resource Key contains only safe characters.
   */
  static isValidId(value: unknown): value is string {
    const idRegex = /^[a-zA-Z0-9\-_]+$/;
    return typeof value === 'string' && idRegex.test(value);
  }

  /**
   * Helper function to validate if a string is a properly formatted
   * UserContent thumbnail URL.
   */
  static isValidUserContentThumbnailUrl(url: string): boolean {
    // Matches
    // https://lh[3-6].googleusercontent.com/(drive-storage|rd-d|d)/[safe_chars]
    const lhRegex =
        /^https:\/\/lh[3-6]\.googleusercontent\.com\/(drive-storage|rd-d|d)\/[a-zA-Z0-9\-_=]+$/;
    return lhRegex.test(url);
  }

  /**
   * Helper function to validate if a string is a properly formatted
   * Drive thumbnail URL.
   */
  static isValidGoogleDriveThumbnailUrl(url: string): boolean {
    const expectedPrefix = `${DRIVE_THUMBNAIL_BASE_URL}?${
        DRIVE_THUMBNAIL_SIZE_PARAM}${DRIVE_THUMBNAIL_ID_PARAM_PREFIX}`;
    if (!url.startsWith(expectedPrefix)) {
      return false;
    }

    const id = url.substring(expectedPrefix.length);
    return this.isValidId(id);
  }

  /**
   * Validates that a thumbnail URL points to a trusted Google domain.
   */
  static sanitizeThumbnailUrl(url: unknown): Url|null {
    if (typeof url !== 'string') {
      return null;
    }

    if (this.isValidUserContentThumbnailUrl(url)) {
      return (url as unknown) as Url;
    }

    if (this.isValidGoogleDriveThumbnailUrl(url)) {
      return (url as unknown) as Url;
    }

    return null;
  }

  /**
   * Validates that an icon URL points to a trusted Google domain.
   */
  static sanitizeIconUrl(url: unknown): Url|null {
    if (typeof url !== 'string') {
      return null;
    }

    // Matches:
    // https://lh[3-6].googleusercontent.com/[size]/hype/[safe_chars]
    // https://drive-thirdparty.googleusercontent.com/[size]/type/[safe_chars]
    const urlRegex =
        /^https:\/\/(lh[3-6]\.googleusercontent\.com|drive-thirdparty\.googleusercontent\.com)\/[0-9]+\/(hype|type)\/[a-zA-Z0-9\-_/.:+=]+$/;
    return urlRegex.test(url) ? url : null;
  }
}
