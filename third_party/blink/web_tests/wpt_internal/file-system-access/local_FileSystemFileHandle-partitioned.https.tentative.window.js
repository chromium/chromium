// META: timeout=long
// META: script=/common/dispatcher/dispatcher.js
// META: script=/common/get-host-info.sub.js
// META: script=/common/utils.js
// META: script=/html/cross-origin-embedder-policy/credentialless/resources/common.js
// META: script=/html/anonymous-iframe/resources/common.js
// META: script=/resources/testdriver.js
// META: script=/resources/testdriver-vendor.js
// META: script=/file-system-access/resources/test-helpers.js
// META: script=support/local-fs-test-helpers.js

const createTestFile = (name, contents) => `
  const dir = await self.showDirectoryPicker();
  const handle = await dir.getFileHandle("${name}", {create: true});
  const writer = await handle.createWritable();
  await writer.write(new Blob(["${contents}"]));
  await writer.close();
`;

const removeTestFile = (name) => `
  const dir = await self.showDirectoryPicker();
  await dir.removeEntry("${name}");
`;

const assertFileContents = (file, contents) => `
  const dir = await self.showDirectoryPicker();
  const handle = await dir.getFileHandle("${file}");
  assert_equals(await getFileContents(handle), "${contents}");
`;

// The following tests make use of helper framed_test to define promise tests
// that send assertion scripts to multiple executor subframes.

framed_test(async (t, sendTo) => {
  await sendTo(sameSiteContexts, assertNumEntries(0));

  // Create file in first-party context.
  await sendTo([FRAME_CONTEXT.firstParty], createTestFile("test.txt", "abc"));
  // Assert file contents from all same-site contexts.
  await sendTo(sameSiteContexts, assertNumEntries(1));
  await sendTo(sameSiteContexts, assertFileContents("test.txt", "abc"));
}, 'getFileHandle can access handles across same-site contexts.');

framed_test(async (t, sendTo) => {
  await sendTo(sameSiteContexts, assertNumEntries(0));

  // Create file in a same-site iframe context.
  await sendTo([FRAME_CONTEXT.thirdPartySameSite], createTestFile("file", "b"));
  await sendTo([FRAME_CONTEXT.thirdPartySameSite], assertNumEntries(1));

  // Remove file from the first-party context.
  await sendTo([FRAME_CONTEXT.firstParty], removeTestFile("file"));
  // Assert same-site iframe context can no longer access file.
  await sendTo([FRAME_CONTEXT.thirdPartySameSite], assertNumEntries(0));
}, 'File handles can be removed from other same-site contexts.');

framed_test(async (t, sendTo) => {
  // Cross-site iframes reject at the cross-origin picker check with
  // SecurityError; same-site credentialless iframes reject with AbortError
  // because their nonce-based StorageKey is treated as third-party.
  await sendTo(crossSiteContexts, assertNoAccess('SecurityError'));
  // TODO(crbug.com/595807058): Expect SecurityError once third-party contexts
  // are rejected before showing the picker.
  await sendTo(
      [FRAME_CONTEXT.anonymousFrameSameSite], assertNoAccess('AbortError'));
}, 'Cross-site and credentialless sub-frames cannot access getFileHandle.');
