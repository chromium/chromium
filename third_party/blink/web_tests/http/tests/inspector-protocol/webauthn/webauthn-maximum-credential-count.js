// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startURL(
      'https://devtools.test:8443/inspector-protocol/webauthn/resources/webauthn-test.https.html',
      'Check that maximumCredentialCountPerRpAndUser controls credential backup count');

  await dp.WebAuthn.enable();

  // Create an authenticator that retains up to 2 resident credentials per
  // (RP ID, user ID) pair.
  const authenticatorId = (await dp.WebAuthn.addVirtualAuthenticator({
                            options: {
                              protocol: 'ctap2',
                              transport: 'usb',
                              hasResidentKey: true,
                              hasUserVerification: true,
                              isUserVerified: true,
                              maximumCredentialCountPerRpAndUser: 2,
                            },
                          })).result.authenticatorId;

  const createdIds = [];
  for (let i = 1; i <= 3; ++i) {
    const result = await session.evaluateAsync(`registerCredential({
      authenticatorSelection: {
        requireResidentKey: true,
      },
    })`);
    const credId =
        await session.evaluate(`base64urlToBase64("${result.credential.id}")`);
    createdIds.push(credId);
    const {credentials} =
        (await dp.WebAuthn.getCredentials({authenticatorId})).result;
    testRunner.log(`After register #${i}: status=${result.status}, count=${
        credentials.length}`);
  }

  // Verify the oldest credential was evicted and the two newest remain.
  const {credentials} =
      (await dp.WebAuthn.getCredentials({authenticatorId})).result;
  const remainingIds = credentials.map(c => c.credentialId);
  testRunner.log(`Oldest evicted: ${!remainingIds.includes(createdIds[0])}`);
  testRunner.log(`Second retained: ${remainingIds.includes(createdIds[1])}`);
  testRunner.log(`Third retained: ${remainingIds.includes(createdIds[2])}`);

  // Verify WebAuthn.addCredential also respects
  // maximumCredentialCountPerRpAndUser.
  await dp.WebAuthn.clearCredentials({authenticatorId});
  const userHandle = btoa('user-2');
  for (let i = 1; i <= 3; ++i) {
    const response = await dp.WebAuthn.addCredential({
      authenticatorId,
      credential: {
        credentialId: btoa(`cred-${i}`),
        rpId: 'devtools.test',
        privateKey: await session.evaluateAsync('generateBase64Key()'),
        signCount: 0,
        isResidentCredential: true,
        userHandle,
      },
    });
    testRunner.log(`addCredential #${i}: ${
        response.error ? response.error.message : 'OK'}`);
  }
  const afterInject =
      (await dp.WebAuthn.getCredentials({authenticatorId})).result.credentials;
  testRunner.log(`Count after addCredential: ${afterInject.length}`);

  await dp.WebAuthn.removeVirtualAuthenticator({authenticatorId});
  testRunner.completeTest();
})
