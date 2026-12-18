# Local File System Access Internal Web Tests

This directory holds Chromium-internal automated web tests for the local File
System Access API (`showSaveFilePicker()` and handle operations on the local
filesystem).

## How Shared OPFS / Local FSA Tests Work

Most File System Access test logic is shared between the Origin Private File
System (OPFS) and the local filesystem in WPT:

- **Shared test scripts:** `external/wpt/fs/script-tests/*.js` (and
  `external/wpt/file-system-access/script-tests/FileSystemDirectoryHandle-move.js`).
  Each script defines tests via a `directory_test(func, description)` harness.
- **OPFS backend (`external/wpt/fs/`):** Loads
  `sandboxed-fs-test-helpers.js`, which implements `directory_test()` using
  `navigator.storage.getDirectory()`.
- **Local filesystem backend (`external/wpt/file-system-access/` and this
  directory):** Loads `local-fs-test-helpers.js`, which implements
  `directory_test()` using `self.showDirectoryPicker()`.

Most `local_*.https.window.js` entry points in this directory reuse those shared
WPT scripts unchanged (the two `*-partitioned.https.tentative.window.js` tests
inline their own logic), swapping in `support/local-fs-test-helpers.js` so that
`content_shell` answers `showDirectoryPicker()` automatically via
`internals.setSelectFileDialogResult([testRunner.getWritableDirectory()])`.

## Why These Copies Exist and Planned End State

The upstream `external/wpt/file-system-access/local_*-manual.https.html` and
`showSaveFilePicker-manual.https.html` tests are not run on CI, and cannot yet
be automated cross-browser because writable temporary directory provisioning
(`browser.createTemporaryDirectory`) is still missing (WebDriver BiDi file
dialog automation via `browser.setFileDialogBehavior` is already available).
Picker tests that only need checked-in fixtures (`showOpenFilePicker()` and
`showDirectoryPicker()`) are already automated in
`external/wpt/file-system-access/`.

These `wpt_internal/` copies are temporary to give Chromium cross-platform CI
coverage today. Once the remaining upstream `external/wpt/file-system-access/`
manual tests migrate to WebDriver BiDi, this directory's remaining copies and
`support/local-fs-test-helpers.js` will be deleted (tracked in
crbug.com/346563686).
