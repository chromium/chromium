# encrypted-media-webaudio-restriction

Runs `media/encrypted-media/webaudio-restriction` with
`--enable-features=EncryptedMediaWebAudioRestriction`.

With the feature on, a `MediaElementAudioSourceNode` connected to a media
element that has MediaKeys outputs silence, as allowed by the W3C EME media
element restrictions:
https://w3c.github.io/encrypted-media/#media-element-restrictions

Chromium applies this as soon as MediaKeys are set, even for clear content.
The spec allows these restrictions but does not require them, so these are
Chromium web tests rather than WPTs. The base tests only run in this suite
(`exclusive_tests: ALL`), because they expect the feature to be on.
