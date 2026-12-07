// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {DrivePickerSanitizer, SanitizationError} from 'chrome://drive-picker-host/untrusted/sanitizer.js';
import {assertEquals, assertTrue} from 'chrome://webui-test/chai_assert.js';

suite('DrivePickerSanitizerTest', function() {
  const pickerKeys = {
    ID: 'id',
    MIME_TYPE: 'mimeType',
    NAME: 'name',
    TYPE: 'type',
    SIZE_BYTES: 'sizeBytes',
    RESOURCE_KEY: 'resourceKey',
    ICON_URL: 'iconUrl',
    DURATION: 'duration',
  };
  const allowedTypes = new Set(['document', 'file', 'photo', 'video']);

  test('SanitizesValidDocument', function() {
    const doc = {
      id: 'valid-id_123',
      mimeType: 'application/pdf',
      name: 'test.pdf',
      type: 'document',
      sizeBytes: 100,
      resourceKey: 'valid-key',
    };

    const sanitized = DrivePickerSanitizer.sanitizeDocument(
        doc as Record<string, unknown>, pickerKeys, allowedTypes);

    assertEquals('valid-id_123', sanitized.id);
    assertEquals('application/pdf', sanitized.mimeType);
    assertEquals('test.pdf', sanitized.name);
    assertEquals('document', sanitized.type);
    assertEquals(100n, sanitized.sizeBytes);
    assertEquals('valid-key', sanitized.resourceKey);
  });

  test('SanitizesValidFile', function() {
    const doc = {
      id: 'valid-id_123',
      mimeType: 'application/zip',
      name: 'test.zip',
      type: 'file',
      sizeBytes: 100,
      resourceKey: 'valid-key',
    };

    const sanitized = DrivePickerSanitizer.sanitizeDocument(
        doc as Record<string, unknown>, pickerKeys, allowedTypes);

    assertEquals('valid-id_123', sanitized.id);
    assertEquals('application/zip', sanitized.mimeType);
    assertEquals('test.zip', sanitized.name);
    assertEquals('file', sanitized.type);
    assertEquals(100n, sanitized.sizeBytes);
    assertEquals('valid-key', sanitized.resourceKey);
  });

  test('SanitizesValidPhoto', function() {
    const iconUrl =
        'https://drive-thirdparty.googleusercontent.com/16/type/image/jpeg';
    const doc = {
      id: 'valid-id',
      mimeType: 'image/jpeg',
      name: 'test.jpg',
      type: 'photo',
      sizeBytes: 100,
      iconUrl,
    };

    const sanitized = DrivePickerSanitizer.sanitizeDocument(
        doc as Record<string, unknown>, pickerKeys, allowedTypes);

    assertEquals('photo', sanitized.type);
    assertEquals('image/jpeg', sanitized.mimeType);
    assertEquals(iconUrl, sanitized.iconUrl);
  });

  test('SanitizesValidVideo', function() {
    const iconUrl =
        'https://drive-thirdparty.googleusercontent.com/16/type/video/mp4';
    const doc = {
      id: 'valid-id',
      mimeType: 'video/mp4',
      name: 'test.mp4',
      type: 'video',
      sizeBytes: 100,
      iconUrl,
    };

    const sanitized = DrivePickerSanitizer.sanitizeDocument(
        doc as Record<string, unknown>, pickerKeys, allowedTypes);

    assertEquals('video', sanitized.type);
    assertEquals('video/mp4', sanitized.mimeType);
    assertEquals(iconUrl, sanitized.iconUrl);
  });

  test('SanitizeDriveIconUrl', function() {
    // Valid hosts and paths.
    const validUrls = [
      'https://lh3.googleusercontent.com/16/hype/pdf',
      'https://lh6.googleusercontent.com/16/type/image/png',
      'https://drive-thirdparty.googleusercontent.com/16/type/pdf',
    ];

    for (const url of validUrls) {
      const sanitized = DrivePickerSanitizer.sanitizeIconUrl(url);
      assertTrue(!!sanitized);
      assertEquals(url, sanitized);
    }

    // Invalid hosts.
    const invalidHosts = [
      'https://malicious.com/16/type/pdf',
      'https://lh7.googleusercontent.com/16/type/pdf',
    ];

    for (const url of invalidHosts) {
      assertEquals(null, DrivePickerSanitizer.sanitizeIconUrl(url));
    }

    // Invalid paths.
    const invalidPaths = [
      'https://lh3.googleusercontent.com/invalid/path',
      'https://lh3.googleusercontent.com/16/other/pdf',
    ];

    for (const url of invalidPaths) {
      assertEquals(null, DrivePickerSanitizer.sanitizeIconUrl(url));
    }
  });

  test('SanitizesValidDocumentWithIconUrl', function() {
    const iconUrl = 'https://lh3.googleusercontent.com/16/hype/pdf';
    const doc = {
      id: 'valid-id',
      mimeType: 'application/pdf',
      name: 'test.pdf',
      type: 'document',
      sizeBytes: 100,
      iconUrl: iconUrl,
    };

    const sanitized = DrivePickerSanitizer.sanitizeDocument(
        doc as Record<string, unknown>, pickerKeys, allowedTypes);

    assertTrue(!!sanitized.iconUrl);
    assertEquals(iconUrl, sanitized.iconUrl);
  });

  test('SanitizesValidDocumentWithStringSize', function() {
    const doc = {
      id: 'valid-id',
      mimeType: 'application/pdf',
      name: 'test.pdf',
      type: 'document',
      sizeBytes: '1234567890123456789',
    };

    const sanitized = DrivePickerSanitizer.sanitizeDocument(
        doc as Record<string, unknown>, pickerKeys, allowedTypes);

    assertEquals(1234567890123456789n, sanitized.sizeBytes);
  });

  test('ThrowsOnInvalidId', function() {
    const doc = {
      id: 'invalid id with spaces',
      mimeType: 'application/pdf',
      name: 'test.pdf',
      type: 'document',
      sizeBytes: 100,
    };

    try {
      DrivePickerSanitizer.sanitizeDocument(
          doc as Record<string, unknown>, pickerKeys, allowedTypes);
      assertTrue(false, 'Should have thrown');
    } catch (e) {
      assertTrue(e instanceof Error);
      assertEquals(String(SanitizationError.INVALID_FILE_ID), e.message);
    }
  });

  test('ThrowsOnUnsupportedType', function() {
    const doc = {
      id: 'valid-id',
      mimeType: 'application/pdf',
      name: 'test.pdf',
      type: 'unsupported',
      sizeBytes: 100,
    };

    try {
      DrivePickerSanitizer.sanitizeDocument(
          doc as Record<string, unknown>, pickerKeys, allowedTypes);
      assertTrue(false, 'Should have thrown');
    } catch (e) {
      assertTrue(e instanceof Error);
      assertEquals(String(SanitizationError.UNSUPPORTED_FILE_TYPE), e.message);
    }
  });

  test('ThrowsOnInvalidSize', function() {
    const doc = {
      id: 'valid-id',
      mimeType: 'application/pdf',
      name: 'test.pdf',
      type: 'document',
      sizeBytes: -1,
    };

    try {
      DrivePickerSanitizer.sanitizeDocument(
          doc as Record<string, unknown>, pickerKeys, allowedTypes);
      assertTrue(false, 'Should have thrown');
    } catch (e) {
      assertTrue(e instanceof Error);
      assertEquals(String(SanitizationError.INVALID_FILE_SIZE), e.message);
    }
  });

  test('StripsInvisibleCharactersFromName', function() {
    const names = [
      // C0 and C1 controls.
      're\u0001po\trt\n.pdf\u007f',
      're\u0080port\u009f.pdf',
      // Tag characters.
      'report\u{E0001}\u{E0041}\u{E007F}.pdf',
      // Zero-width characters.
      're\u200Bpo\u200Crt\u200D.\u2060pdf\uFEFF',
      // BiDi controls.
      '\u202Are\u202Bpo\u202Crt\u202D.pdf\u202E',
      '\u2066re\u2067po\u2068rt\u2069.pdf',
      're\u200Epo\u200Frt\u061C.pdf',
      // Variation selectors.
      're\uFE00port\uFE0F.pdf\u{E0100}',
      // Line and paragraph separators, soft hyphen.
      'report\u2028.\u2029pdf',
      're\u00ADport.pdf',
    ];

    for (const name of names) {
      const doc = {
        id: 'valid-id',
        mimeType: 'application/pdf',
        name,
        type: 'document',
        sizeBytes: 100,
      };
      const sanitized = DrivePickerSanitizer.sanitizeDocument(
          doc as Record<string, unknown>, pickerKeys, allowedTypes);
      assertEquals('report.pdf', sanitized.name, JSON.stringify(name));
    }
  });

  test('KeepsVisibleNonAsciiName', function() {
    const names = [
      '\u62A5\u544A \u8CC7\u6599.pdf',
      'R\u00E9sum\u00E9 d\u2019\u00E9t\u00E9.pdf',
      '\u062A\u0642\u0631\u064A\u0631.pdf',
      'Report \u{1F600}.pdf',
    ];

    for (const name of names) {
      const doc = {
        id: 'valid-id',
        mimeType: 'application/pdf',
        name,
        type: 'document',
        sizeBytes: 100,
      };
      const sanitized = DrivePickerSanitizer.sanitizeDocument(
          doc as Record<string, unknown>, pickerKeys, allowedTypes);
      assertEquals(name, sanitized.name);
    }
  });

  test('ThrowsOnNameWithOnlyInvisibleOrWhitespaceCharacters', function() {
    const names = [
      '\u200B\u202E\u{E0041}\n',
      '   ',
      '\u200B ',
      '\u00A0\u3000',
    ];

    for (const name of names) {
      const doc = {
        id: 'valid-id',
        mimeType: 'application/pdf',
        name,
        type: 'document',
        sizeBytes: 100,
      };

      try {
        DrivePickerSanitizer.sanitizeDocument(
            doc as Record<string, unknown>, pickerKeys, allowedTypes);
        assertTrue(false, `Should have thrown for ${JSON.stringify(name)}`);
      } catch (e) {
        assertTrue(e instanceof Error);
        assertEquals(
            String(SanitizationError.INVALID_FILE_METADATA), e.message);
      }
    }
  });

  test('SanitizesInvalidResourceKey', function() {
    const doc = {
      id: 'valid-id',
      mimeType: 'application/pdf',
      name: 'test.pdf',
      type: 'document',
      sizeBytes: 100,
      resourceKey: 'invalid key',
    };

    const sanitized = DrivePickerSanitizer.sanitizeDocument(
        doc as Record<string, unknown>, pickerKeys, allowedTypes);

    assertEquals(null, sanitized.resourceKey);
  });

  test('SanitizesVideoDurationSec', function() {
    const validDoc = {
      id: 'valid-video',
      mimeType: 'video/mp4',
      name: 'clip.mp4',
      type: 'video',
      sizeBytes: 1024,
      duration: 3660.5,
    };
    assertEquals(
        3660.5,
        DrivePickerSanitizer
            .sanitizeDocument(
                validDoc as Record<string, unknown>, pickerKeys, allowedTypes)
            .videoDurationSec);

    const zeroDoc = {...validDoc, duration: 0};
    assertEquals(
        0,
        DrivePickerSanitizer
            .sanitizeDocument(
                zeroDoc as Record<string, unknown>, pickerKeys, allowedTypes)
            .videoDurationSec);

    for (const invalid of [-1, Number.NaN, Number.POSITIVE_INFINITY, '60']) {
      const invalidDoc = {...validDoc, duration: invalid};
      assertEquals(
          null,
          DrivePickerSanitizer
              .sanitizeDocument(
                  invalidDoc as Record<string, unknown>, pickerKeys,
                  allowedTypes)
              .videoDurationSec);
    }
  });
});
