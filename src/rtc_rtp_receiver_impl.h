#ifndef LIB_WEBRTC_RTC_RTP_RECEIVER_IMPL_HXX
#define LIB_WEBRTC_RTC_RTP_RECEIVER_IMPL_HXX

#include "api/frame_transformer_interface.h"
#include "api/media_types.h"
#include "api/rtp_receiver_interface.h"
#include "rtc_base/synchronization/mutex.h"
#include "rtc_rtp_receiver.h"

namespace libwebrtc {

// Forwards depacketized, still encoded frames to an observer. The receiver
// owns one instance and reuses it when the observer changes.
class EncodedFrameTransformer : public webrtc::FrameTransformerInterface {
 public:
  void SetVideoObserver(RTCEncodedVideoFrameObserver* observer);
  void SetAudioObserver(RTCEncodedAudioFrameObserver* observer);
  bool HasObserver() const;
  void SetDecodeVideoFrames(bool enabled);

  void Transform(
      std::unique_ptr<webrtc::TransformableFrameInterface> frame) override;
  void RegisterTransformedFrameCallback(webrtc::scoped_refptr<
      webrtc::TransformedFrameCallback> callback) override;
  void RegisterTransformedFrameSinkCallback(
      webrtc::scoped_refptr<webrtc::TransformedFrameCallback> callback,
      uint32_t ssrc) override;
  void UnregisterTransformedFrameCallback() override;
  void UnregisterTransformedFrameSinkCallback(uint32_t ssrc) override;

 private:
  mutable webrtc::Mutex mutex_;
  RTCEncodedVideoFrameObserver* video_observer_ = nullptr;
  RTCEncodedAudioFrameObserver* audio_observer_ = nullptr;
  // The receiver's callbacks. They are used to pass frames through to the
  // decoder while no observer is installed.
  webrtc::scoped_refptr<webrtc::TransformedFrameCallback> video_callback_;
  webrtc::scoped_refptr<webrtc::TransformedFrameCallback> audio_callback_;
  // When true, video frames go to the decoder after the observer has seen
  // them. Protected by mutex_ like the members above.
  bool decode_video_frames_ = false;
};

class RTCRtpReceiverImpl : public RTCRtpReceiver,
                           webrtc::RtpReceiverObserverInterface {
 public:
  RTCRtpReceiverImpl(
      webrtc::scoped_refptr<webrtc::RtpReceiverInterface> rtp_receiver);

  virtual scoped_refptr<RTCMediaTrack> track() const override;
  virtual scoped_refptr<RTCDtlsTransport> dtls_transport() const override;
  virtual const vector<string> stream_ids() const override;
  virtual vector<scoped_refptr<RTCMediaStream>> streams() const override;
  virtual RTCMediaType media_type() const override;
  virtual const string id() const override;
  virtual scoped_refptr<RTCRtpParameters> parameters() const override;
  virtual bool set_parameters(
      scoped_refptr<RTCRtpParameters> parameters) override;
  virtual void SetObserver(RTCRtpReceiverObserver* observer) override;
  virtual void SetJitterBufferMinimumDelay(double delay_seconds) override;
  virtual void SetEncodedVideoFrameObserver(
      RTCEncodedVideoFrameObserver* observer) override;
  virtual void SetEncodedAudioFrameObserver(
      RTCEncodedAudioFrameObserver* observer) override;
  virtual void RequestKeyFrame() override;
  virtual void SetEncodedVideoFrameDecodingEnabled(bool enabled) override;
  webrtc::scoped_refptr<webrtc::RtpReceiverInterface> rtp_receiver();

 private:
  webrtc::scoped_refptr<webrtc::RtpReceiverInterface> rtp_receiver_;
  RTCRtpReceiverObserver* observer_;
  webrtc::scoped_refptr<EncodedFrameTransformer> encoded_frame_transformer_;
  // Saved because SetEncodedVideoFrameDecodingEnabled may run before the
  // transformer exists. Only the platform thread touches this one; the copy
  // inside the transformer carries the switch across threads.
  bool decode_video_frames_ = false;

  virtual void OnFirstPacketReceived(webrtc::MediaType media_type) override;

};  // namespace libwebrtc

}  // namespace libwebrtc

#endif  // !LIB_WEBRTC_RTP_RECEIV