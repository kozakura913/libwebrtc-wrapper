# Encoded relay libwebrtc fork

This branch of `libwebrtc-wrapper` carries the wrapper changes used by the
flutter-webrtc encoded relay PoC. The changes used to live as patches in the
flutter-webrtc repository; they are now committed directly to the wrapper
sources on this branch.

The fork publishes Linux x64 and Windows x64 libwebrtc archives from this
repository's GitHub Releases. flutter-webrtc selects those archives through
`third_party/libwebrtc_version.ini`; the wrapper sources are not rebuilt by the
plugin.

## Wrapper changes

- `include/rtc_rtp_receiver.h` and `src/rtc_rtp_receiver_impl.*`: expose
  encoded video and audio frames from an `RTCRtpReceiver` without decoding
  them. With no observer set the receiver still forwards frames to its
  decoder, because WebRTC's `SetFrameTransformer` does not accept nullptr.
  `SetEncodedVideoFrameDecodingEnabled(true)` additionally hands every video
  frame to the receiver's own decoder after the observer has seen it, so a
  relay-backed receiver can still render its media track (off by default,
  costs CPU per frame, and never changes what the observer receives).
- `include/rtc_video_frame.h` and `src/rtc_video_frame_impl.*`: add
  `RTCVideoFrame::CreateEncoded` and keep encoded frames out of the video
  adapter. A frame can carry a ref-counted `RTCKeyFrameRequestSink` so the
  encoder can ask the relay for a key frame; the sink is an interface because
  plugin and library use different standard libraries. The sender's RTP
  timestamp travels on the frame, and the custom video source derives a
  strictly increasing `ntp_time_ms` from it so frames arriving in the same
  millisecond are not dropped by `VideoStreamEncoder`.
- `src/passthrough_video_encoder.*`: add the switching H.264 and AV1
  passthrough encoder and factory wrapper. AV1 is limited to L1T1 and needs
  the frame dependency structure the encoder attaches to key frames. The
  factory adds the passthrough formats to both `GetSupportedFormats()` and
  `GetImplementations()`: the SDP offer reads the former, while the sender
  picks its codec from the latter in `SelectSendVideoCodecs()`. The added AV1
  format advertises L1T1 in its `scalability_modes`, because
  `CheckScalabilityModeValues()` validates every `SetParameters()` carrying a
  mode against the negotiated codec and refuses modes that are not advertised.
  Delta frames are held until a key frame only when the input timeline proves
  a hole: a gap in the sender's `source_sequence` (assigned by the custom video
  source), an NTP jump over 500 ms, or a failed `OnEncodedImage` call. A
  `frame_types` KEY request (viewer PLI/FIR or `setParameters`) is only logged
  and never arms the wait: the WHIP receiver may ignore such requests, and
  freezing on every one keeps a self-sustaining stall cascade going. When the
  wait starts, the encoder asks the sender for a key frame once through the
  ref-counted sink that the frame carries. The dependency descriptor structure
  also carries the encoder's `resolutions`, the way `LibaomAv1Encoder` reports
  them, so an SFU can resolve the layer size of the relayed stream.
- `include/rtc_passthrough_audio.h` and `src/passthrough_audio_encoder.*`:
  add the Opus passthrough encoder and factory wrapper. Relayed Opus packets
  travel through the local audio source as PCM carriers, so they are never
  decoded and re-encoded.
- `src/rtc_desktop_media_list_impl.*`: make `MediaSourceImpl::thumbnail_` safe
  against concurrent access. The X11 thumbnail worker, the capturer's
  `worker_thread_` and the signaling thread touched it without a lock while
  the screen-share picker requested thumbnails, corrupting the heap (a
  use-after-free). `thumbnail_` now sits behind a `webrtc::Mutex`, and
  `SaveCaptureResult()` rejects null frames, non-positive sizes and short
  strides, recreates the I420 buffer per dimension instead of by pixel count,
  and converts with `libyuv::ARGBToI420` on non Windows builds, where the
  Windows-only `libyuv::ConvertToI420` path read outside the frame.

## Build layout

- `VERSIONS`: pinned WebRTC and webrtc-build commits, GN arguments, the
  bundle release tag and the artifact tag, and the wrapper base commit used by
  the API check.
- `patches/core/add-webrtc-bundle-target.patch`: adds the `webrtc_bundle`
  complete static library used by stage A.
- `patches/*.patch`: upstream WebRTC patches that this wrapper applies to the
  WebRTC tree (`custom_audio_source_m150`,
  `add_libwebrtc_build_target`, the Linux desktop-capture fix on Linux, and
  the Windows shared-mode sample-rate fix on Windows).
- `scripts/stage_a.py`: builds the bundle (slow, run manually or from the
  bundle workflow).
- `scripts/stage_b.py`: builds and packages `libwebrtc.so` from a bundle. It
  links against the sysroot libraries shipped in the bundle, so the result
  keeps stage A's glibc baseline instead of the build host's.
- `scripts/stage_windows.py`: builds and packages the Windows x64 DLL with
  GN/Ninja from the pinned webrtc-build scripts. It copies this checkout into
  the WebRTC tree with the upstream Windows wrapper patches listed in
  `VERSIONS`, and uses the `windows.gn_args` entries there (including
  `use_rtti=true`, which the fork sources need and Chromium disables by
  default). The result has the upstream `libwebrtc-win-x64-release.zip` layout
  (`lib/libwebrtc.dll`, `lib/libwebrtc.dll.lib`, `include/`, `LICENSE`).
- `scripts/verify.py`: compares exported symbols with the reference build.
- `scripts/check_wrapper_api.py`: rejects standard library types in public
  headers changed relative to `wrapper_base_commit`.
- `scripts/relay_detach_test.py`: builds and runs the native tests in `tests/`
  against a bundle; each test file documents what it checks in its header.
  `tests/relay_detach_contract_test.cc` also builds against the pre-fix patch,
  where it fails.

## Releases

`.github/workflows/libwebrtc-build.yml` builds the bundle when needed and
publishes `libwebrtc-linux-x64-release.zip` and
`libwebrtc-win-x64-release.zip` to the `artifact_tag` Release in this
repository. `release_tag` is the persistent store and cache key for the stage A
bundle; bump it when the WebRTC commit, the core GN patch, the GN args, or the
bundle layout change. Wrapper-only changes reuse the cached bundle.

flutter-webrtc's `third_party/libwebrtc_version.ini` must use this repository's
release URL and pin `binary_version_linux` / `binary_version_windows` to the
`artifact_tag`, with the matching `sha256_linux` / `sha256_windows` values.
