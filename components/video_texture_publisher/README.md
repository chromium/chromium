# Video Texture Publisher

`//components/video_texture_publisher` provides opt-in zero-copy GPU video
texture publishing (`--video-texture-share-name`) shared across multiple
`//content` embedders (`//headless` and `//chrome`).

It captures composited `WebContents` frames via
`viz::ClientFrameSinkVideoCapturer` with native GPU handles
(`BufferFormatPreference::kPreferSharedImageWithNativeHandle`) and publishes
them to local inter-process GPU texture receivers (Syphon on macOS, Spout2 on
Windows) without CPU pixel readback.
