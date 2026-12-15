solutions = [
  {
    "name": "src",
    "url": "https://chromium.googlesource.com/chromium/src.git",
    "custom_deps": {},
    "custom_vars": {
      "checkout_src_internal": True,
      "checkout_mesa": True,
      "checkout_mutter": True,
      "ios_internal_run_setup_gn": False,
      "ios_ai_toolkit": "none",
    },
  },
]
target_os = ["android", "chromeos", "fuchsia", "ios", "mac", "win"]
