(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {dp, session} = await testRunner.startBlank(
      `Verify Network.emulateNetworkConditionsByRule with blockP2P blocks WebRTC ICE candidate gathering without Network.enable.`);

  function gatherIceCandidates() {
    return session.evaluateAsync(async () => {
      const pc = new RTCPeerConnection({
        iceServers: [{urls: 'stun:stun.example.invalid:3478'}],
      });
      pc.createDataChannel('test');
      const candidates = [];
      const gatheringComplete = new Promise(resolve => {
        pc.onicecandidate = (event) => {
          if (event.candidate) {
            candidates.push(event.candidate.candidate);
          } else {
            resolve();
          }
        };
      });
      const offer = await pc.createOffer();
      await pc.setLocalDescription(offer);
      await gatheringComplete;
      pc.close();
      return candidates.length;
    });
  }

  // First, block P2P using a URL-pattern rule and blockP2P: true (without
  // Network.enable).
  await dp.Network.emulateNetworkConditionsByRule({
    matchedNetworkConditions: [{
      urlPattern: 'https://*/*',
      latency: 0,
      downloadThroughput: -1,
      uploadThroughput: -1,
      offline: true,
    }],
    blockP2P: true,
  });

  const blockedCount = await gatherIceCandidates();
  testRunner.log('Candidates gathered when blockP2P=true: ' + blockedCount);

  // Now clear P2P blocking and verify ICE candidates can be gathered.
  await dp.Network.emulateNetworkConditionsByRule({
    matchedNetworkConditions: [],
    blockP2P: false,
  });

  const unblockedCount = await gatherIceCandidates();
  testRunner.log('Candidates gathered when blockP2P=false (> 0): ' +
                 (unblockedCount > 0));

  testRunner.completeTest();
})
