# Repository guidelines

This branch contains the Android sender. The website lives on `main`.

- Keep Java UI, services and JNI declarations in `app/` and C++20 protocol,
  media and crypto in `native/`. Use two-space indentation for Java and C++.
- Run `python test.py` and `python build.py --configuration debug` from the
  repository root. Follow [the developer guide](docs/DEVELOPMENT.md) for SDK
  paths and native tests. Add focused regression cases for protocol changes.
- Report physical-device, emulator and synthetic receiver results separately.
- Keep signing keys, credentials, APKs, AABs and generated native libraries
  outside Git. Retain upstream notices. Follow
  [the distribution guide](docs/DISTRIBUTION.md) when publishing binaries.
