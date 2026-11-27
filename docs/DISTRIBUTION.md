# Distributing an Android build

Build and tag the source revision used for the signed APK or AAB. Keep the exact
release package, its SHA-256 checksum and the matching
`artifacts/PlayBridge-<version>-licenses.zip` together. The build generates the
license archive for the selected crypto backend.

Provide an equivalent download for the complete corresponding source on the same
release page. Include the Java and C++ code, build and packaging scripts, and
the exact sources for required non-system dependencies, including the selected
statically linked crypto backend. A GitHub-generated source archive contains the
tracked tree and therefore does not include crypto sources fetched by xmake.
The complete corresponding source can be provided as a separate archive.

An existing binary release needs its own matching source. Confirm which source
revision and dependencies produced it before associating a source archive with
it. If that provenance is unavailable, publish a newly versioned, verified
build with its own source and license archive.

Keep signing files and device pairing credentials private. See
[GPLv3 section 6](../LICENSE) and the
[third-party notices](../licenses/THIRD_PARTY_NOTICES.md).
