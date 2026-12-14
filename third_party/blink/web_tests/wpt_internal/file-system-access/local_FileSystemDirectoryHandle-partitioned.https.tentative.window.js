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

const createTestDir = (name) => `
  const dir = await self.showDirectoryPicker();
  await dir.getDirectoryHandle("${name}", {create: true});
`;

const removeTestDir = (name) => `
  const dir = await self.showDirectoryPicker();
  await dir.removeEntry("${name}", {recursive: true});
`;

// The following tests make use of helper framed_test to define promise tests
// that send assertion scripts to multiple executor subframes.

framed_test(async (t, sendTo) => {
  await sendTo(sameSiteContexts, assertNumEntries(0));

  // Create directory in a same-site iframe context.
  await sendTo([FRAME_CONTEXT.thirdPartySameSite], createTestDir("test"));

  // Assert we can see the directory from all same-site contexts.
  await sendTo(sameSiteContexts, assertNumEntries(1));
}, 'getDirectoryHandle can access handles across same-site contexts.');

framed_test(async (t, sendTo) => {
  await sendTo(sameSiteContexts, assertNumEntries(0));

  // Create a test directory in a same-site iframe context.
  await sendTo([FRAME_CONTEXT.thirdPartySameSite], createTestDir("file"));
  await sendTo([FRAME_CONTEXT.thirdPartySameSite], assertNumEntries(1));

  // Remove directory from the first-party context.
  await sendTo([FRAME_CONTEXT.firstParty], removeTestDir("file"));
  // Assert same-site iframe context can no longer access directory.
  await sendTo([FRAME_CONTEXT.thirdPartySameSite], assertNumEntries(0));
}, 'Directory handles can be removed from other same-site contexts.');

framed_test(async (t, sendTo) => {
  // Both cross-site iframes and same-site credentialless iframes (whose
  // nonce-based StorageKey is third-party) reject upfront with SecurityError.
  await sendTo(
      [...crossSiteContexts, FRAME_CONTEXT.anonymousFrameSameSite],
      assertNoAccess('SecurityError'));
}, 'Cross-site and credentialless sub-frames cannot access getDirectoryHandle.');
