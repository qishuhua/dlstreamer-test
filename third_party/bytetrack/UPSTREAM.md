Source: FoundationVision/ByteTrack, revision d1bf0191adff59bc8fcfeaa0b33d3d1642552a99 (MIT).
The C++ tracker, Kalman filter and assignment are from deploy/ncnn/cpp.
The ncNN demo is not included. The OpenCV include is narrowed to core types.
The adapter feeds only person detections and starts a new tracker on stream discontinuities.
