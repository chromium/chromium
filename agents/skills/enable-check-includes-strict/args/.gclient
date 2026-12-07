solutions = [
  {
    "name": "src",
    "url": "https://chromium.googlesource.com/chromium/src.git",
    "custom_deps": {},
    "custom_vars": {
      "checkout_src_internal": True,
      "checkout_mesa": True,
      "checkout_mutter": True,
    },
  },
]
target_os = ["android", "chromeos", "fuchsia", "mac", "win"]
