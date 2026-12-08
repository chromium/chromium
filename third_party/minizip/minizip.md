Minizip is a library in //third_party/minizip [1]. Its zip and unzip
tools can be built in a developer checkout for testing purposes with:

```shell
  autoninja -C out/Release minizip_bin
  autoninja -C out/Release miniunz_bin
```

[1] Upstream is https://github.com/madler/zlib/tree/master/contrib/minizip
