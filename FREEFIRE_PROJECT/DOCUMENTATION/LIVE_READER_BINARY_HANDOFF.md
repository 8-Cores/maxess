# Live reader binary handoff

See ANDROID_PROJECTION_LAB/README.md for build and bounds semantics. The native reader is TEST_BLOCKS/th_live_reader_binary_probe.c and streams fixed-size little-endian frames to the Android service.

Protocol v1 uses a 184-byte frame header and 40-byte per-entity records. Each entity record carries its replication dictionary index, root XYZ, effective legacy CharacterController height/radius, and center XYZ. The service validates protocol identity and frame lengths before constructing the root-anchored controller envelope and projecting it through the existing camera path.

The reader excludes local and teammate records when classification flags are valid, omits the observed collapsed-dimensions death/despawn state, and skips PhysicalCCT mode until its center path is supported. This is a controller-derived upright envelope, not a skinned-mesh silhouette.

Source changes are not device validation. Confirm CI APK build, then test entity count, filtering, posture changes, death/despawn, camera movement, and frame pacing on the authorized test device.
