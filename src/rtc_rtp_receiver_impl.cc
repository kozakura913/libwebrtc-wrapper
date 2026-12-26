#include "rtc_rtp_receiver_impl.h"

#include <utility>

#include "api/make_ref_counted.h"
#include "base/refcountedobject.h"
#include "rtc_audio_track_impl.h"
#include "rtc_dtls_transport_impl.h"
#include "rtc_media_stream_impl.h"
#include "rtc_rtp_parameters_impl.h"
#include "rtc_video_track_impl.h"

namespace libwebrtc {

namespace {

RTCEncodedVideoCodec ToEncodedVideoCodec(webrtc::VideoCodecType type) {
  switch (type) {
    case webrtc::VideoCodecType::kVideoCodecH264:
      return RTCEncodedVideoCodec::kH264;
    case webrtc::VideoCodecType::kVideoCodecAV1:
      return RTCEncodedVideoCodec::kAV1;
    default:
      return RTCEncodedVideoCodec::kUnknown;
  }
}

}  // namespace

void EncodedFrameTransformer::SetVideoObserver(
    RTCEncodedVideoFrameObserver* observer) {
  webrtc::MutexLock lock(&mutex_);
  video_observer_ = observer;
}

void EncodedFrameTransformer::SetAudioObserver(
    RTCEncodedAudioFrameObserver* observer) {
  webrtc::MutexLock lock(&mutex_);
  audio_observer_ = observer;
}

bool EncodedFrameTransformer::HasObserver() const {
  webrtc::MutexLock lock(&mutex_);
  return video_observer_ != nullptr || audio_observer_ != nullptr;
}

void EncodedFrameTransformer::SetDecodeVideoFrames(bool enabled) {
  webrtc::MutexLock lock(&mutex_);
  decode_video_frames_ = enabled;
}

void EncodedFrameTransformer::Transform(
    std::unique_ptr<webrtc::TransformableFrameInterface> frame) {
  if (!frame) {
    return;
  }

  // The callback runs while the lock is held. That keeps the observer alive
  // for the duration of the call: setting an observer to nullptr returns only
  // after an in-flight callback has finished.
  webrtc::MutexLock lock(&mutex_);

  if (auto* video_frame =
          dynamic_cast<webrtc::TransformableVideoFrameInterface*>(
              frame.get())) {
    if (!video_observer_) {
      // WebRTC does not accept nullptr in SetFrameTransformer: it builds a
      // delegate and dereferences the transformer in Init(). Keep the
      // transformer installed and hand the frame back to the decoder instead.
      if (video_callback_) {
        video_callback_->OnTransformedFrame(std::move(frame));
      }
      return;
    }
    const webrtc::VideoFrameMetadata metadata = video_frame->Metadata();
    const std::span<const uint8_t> data = video_frame->GetData();
    video_observer_->OnEncodedVideoFrame(
        data.data(), data.size(),
        ToEncodedVideoCodec(video_frame->header().codec),
        video_frame->IsKeyFrame(), metadata.GetWidth(), metadata.GetHeight(),
        video_frame->GetTimestamp());
    if (decode_video_frames_ && video_callback_) {
      // Preview decoding: the relay has had the frame, so the receiver's own
      // decoder may see it too. The relay path itself is unchanged.
      video_callback_->OnTransformedFrame(std::move(frame));
    }
    return;
  }

  if (auto* audio_frame =
          dynamic_cast<webrtc::TransformableAudioFrameInterface*>(
              frame.get())) {
    if (!audio_observer_) {
      if (audio_callback_) {
        audio_callback_->OnTransformedFrame(std::move(frame));
      }
      return;
    }
    const std::span<const uint8_t> data = audio_frame->GetData();
    const std::string mime_type = audio_frame->GetMimeType();
    audio_observer_->OnEncodedAudioFrame(data.data(), data.size(),
                                         mime_type.c_str(),
                                         audio_frame->GetTimestamp());
  }
}

void EncodedFrameTransformer::RegisterTransformedFrameCallback(
    webrtc::scoped_refptr<webrtc::TransformedFrameCallback> callback) {
  webrtc::MutexLock lock(&mutex_);
  audio_callback_ = std::move(callback);
}

void EncodedFrameTransformer::RegisterTransformedFrameSinkCallback(
    webrtc::scoped_refptr<webrtc::TransformedFrameCallback> callback,
    uint32_t /*ssrc*/) {
  webrtc::MutexLock lock(&mutex_);
  video_callback_ = std::move(callback);
}

void EncodedFrameTransformer::UnregisterTransformedFrameCallback() {
  webrtc::MutexLock lock(&mutex_);
  audio_callback_ = nullptr;
}

void EncodedFrameTransformer::UnregisterTransformedFrameSinkCallback(
    uint32_t /*ssrc*/) {
  webrtc::MutexLock lock(&mutex_);
  video_callback_ = nullptr;
}

RTCRtpReceiverImpl::RTCRtpReceiverImpl(
    webrtc::scoped_refptr<webrtc::RtpReceiverInterface> rtp_receiver)
    : rtp_receiver_(rtp_receiver), observer_(nullptr) {}

webrtc::scoped_refptr<webrtc::RtpReceiverInterface>
RTCRtpReceiverImpl::rtp_receiver() {
  return rtp_receiver_;
}

void RTCRtpReceiverImpl::OnFirstPacketReceived(webrtc::MediaType media_type) {
  if (nullptr != observer_) {
    observer_->OnFirstPacketReceived(static_cast<RTCMediaType>(media_type));
  }
}

scoped_refptr<RTCMediaTrack> RTCRtpReceiverImpl::track() const {
  webrtc::scoped_refptr<webrtc::MediaStreamTrackInterface> track =
      rtp_receiver_->track();
  if (nullptr == track.get()) {
    return scoped_refptr<RTCMediaTrack>();
  }
  if (track->kind() == webrtc::MediaStreamTrackInterface::kVideoKind) {
    return scoped_refptr<RTCMediaTrack>(new RefCountedObject<VideoTrackImpl>(
        webrtc::scoped_refptr<webrtc::VideoTrackInterface>(
            static_cast<webrtc::VideoTrackInterface*>(track.get()))));
  } else if (track->kind() == webrtc::MediaStreamTrackInterface::kAudioKind) {
    return scoped_refptr<RTCMediaTrack>(new RefCountedObject<AudioTrackImpl>(
        webrtc::scoped_refptr<webrtc::AudioTrackInterface>(
            static_cast<webrtc::AudioTrackInterface*>(track.get()))));
  }
  return scoped_refptr<RTCMediaTrack>();
}
scoped_refptr<RTCDtlsTransport> RTCRtpReceiverImpl::dtls_transport() const {
  if (nullptr == rtp_receiver_->dtls_transport().get()) {
    return scoped_refptr<RTCDtlsTransport>();
  }

  return new RefCountedObject<RTCDtlsTransportImpl>(
      rtp_receiver_->dtls_transport());
}

const vector<string> RTCRtpReceiverImpl::stream_ids() const {
  std::vector<string> vec;
  for (auto item : rtp_receiver_->stream_ids()) {
    vec.push_back(item);
  }
  return vec;
}

vector<scoped_refptr<RTCMediaStream>> RTCRtpReceiverImpl::streams() const {
  std::vector<scoped_refptr<RTCMediaStream>> streams;
  for (auto item : rtp_receiver_->streams()) {
    streams.push_back(new RefCountedObject<MediaStreamImpl>(item));
  }
  return streams;
}

RTCMediaType RTCRtpReceiverImpl::media_type() const {
  return static_cast<RTCMediaType>(rtp_receiver_->media_type());
}

const string RTCRtpReceiverImpl::id() const { return rtp_receiver_->id(); }
scoped_refptr<RTCRtpParameters> RTCRtpReceiverImpl::parameters() const {
  return new RefCountedObject<RTCRtpParametersImpl>(
      rtp_receiver_->GetParameters());
}
bool RTCRtpReceiverImpl::set_parameters(
    scoped_refptr<RTCRtpParameters> parameters) {
  return rtp_receiver_->SetParameters(
      static_cast<RTCRtpParametersImpl*>(parameters.get())->rtp_parameters());
}
void RTCRtpReceiverImpl::SetObserver(RTCRtpReceiverObserver* observer) {
  observer_ = observer;
  if (nullptr == observer) {
    rtp_receiver_->SetObserver(nullptr);
  } else {
    rtp_receiver_->SetObserver(this);
  }
}

void RTCRtpReceiverImpl::SetJitterBufferMinimumDelay(double delay_seconds) {
  rtp_receiver_->SetJitterBufferMinimumDelay(delay_seconds);
}

void RTCRtpReceiverImpl::SetEncodedVideoFrameObserver(
    RTCEncodedVideoFrameObserver* observer) {
  if (!encoded_frame_transformer_.get()) {
    if (observer == nullptr) {
      return;
    }
    encoded_frame_transformer_ =
        webrtc::make_ref_counted<EncodedFrameTransformer>();
    // A preview flag set before any observer was attached takes effect here.
    encoded_frame_transformer_->SetDecodeVideoFrames(decode_video_frames_);
  }
  encoded_frame_transformer_->SetVideoObserver(observer);
  // WebRTC's SetFrameTransformer cannot uninstall a transformer: passing
  // nullptr makes video and audio receivers construct a delegate around it and
  // crash in Init(). Keep it installed and let EncodedFrameTransformer forward
  // frames to the decoder while no observer is set.
  if (encoded_frame_transformer_->HasObserver()) {
    rtp_receiver_->SetFrameTransformer(encoded_frame_transformer_);
  }
}

void RTCRtpReceiverImpl::SetEncodedAudioFrameObserver(
    RTCEncodedAudioFrameObserver* observer) {
  if (!encoded_frame_transformer_.get()) {
    if (observer == nullptr) {
      return;
    }
    encoded_frame_transformer_ =
        webrtc::make_ref_counted<EncodedFrameTransformer>();
    // A preview flag set before any observer was attached takes effect here.
    encoded_frame_transformer_->SetDecodeVideoFrames(decode_video_frames_);
  }
  encoded_frame_transformer_->SetAudioObserver(observer);
  if (encoded_frame_transformer_->HasObserver()) {
    rtp_receiver_->SetFrameTransformer(encoded_frame_transformer_);
  }
}

void RTCRtpReceiverImpl::RequestKeyFrame() {
  webrtc::scoped_refptr<webrtc::MediaStreamTrackInterface> track =
      rtp_receiver_->track();
  if (!track.get() ||
      track->kind() != webrtc::MediaStreamTrackInterface::kVideoKind) {
    return;
  }
  auto* video_track = static_cast<webrtc::VideoTrackInterface*>(track.get());
  if (video_track->GetSource() != nullptr) {
    video_track->GetSource()->GenerateKeyFrame();
  }
}

void RTCRtpReceiverImpl::SetEncodedVideoFrameDecodingEnabled(bool enabled) {
  // Called from the platform thread. Transform() reads the transformer's copy
  // from the network thread, protected by the transformer's mutex.
  decode_video_frames_ = enabled;
  if (encoded_frame_transformer_.get()) {
    encoded_frame_transformer_->SetDecodeVideoFrames(enabled);
  }
}

}  // namespace libwebrtc
