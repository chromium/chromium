This suite runs the html-in-canvas privacy tests with
`--disable-blink-features=ReadBackDisallowedMitigation`, so that the paint-time
protections against reading back cross-origin content are tested without the
read-back-disallowed defense-in-depth stripping in `ContentLayerClientImpl` and
`PaintArtifactCompositor`.
