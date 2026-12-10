## Run Videocalls

Voice and video messages work in the core app. Live calls use a separate [Videocalls v0.2.0 service](https://github.com/mattmezza/videocalls/tree/v0.2.0) for media over WebRTC. Deploy it with a reachable public media address, UDP range, and TURN endpoints. Configure its allowed origin to the exact Super Simple Chat URL. [Videocalls deployment guide](https://github.com/mattmezza/videocalls/blob/v0.2.0/docs/deployment.md)

| Setting | Purpose |
| --- | --- |
| `SSC_VIDEOCALLS_URL` | Control API origin, e.g. `https://calls.example.com:8443`. |
| `SSC_VIDEOCALLS_API_KEY` | Server-side Videocalls API key. |
| `SSC_VIDEOCALLS_SIGNAL_ORIGIN` | Browser-reachable signaling origin, e.g. `wss://calls.example.com:8443`. Use the origin before `/v1/signal`. |
| `SSC_VIDEOCALLS_CA_FILE` | Optional PEM bundle for a private control API CA. |
| `SSC_CALL_RECORDINGS` | Set to `1` to enable browser recordings when [S3 storage](/docs/configure/#attachment-storage) is configured. Default `0`. |

Keep the control key on the server and restrict access to the control API. Browser clients connect to the configured signaling origin. Super Simple Chat checks channel membership before creating short-lived join credentials and supports one signaling origin per installation.

## Join and use a call

In the conversation header, use the phone button to start an audio call or the camera button to start a video call. Starting a call posts a system message in the conversation. Use **Join call** while it is active. When the call ends, the message shows its duration and participant count. Open **Chat** during the call to write in the original message’s thread. Replies and attachments remain accessible from the conversation afterward.

**Minimize call** keeps the connection running while you browse and compose. The movable preview shows the current screen share or a participant’s camera. Drag it to reposition it or use the arrow keys on its move button. Select **Return to call** to restore the call window. Reloading or closing the app ends your connection.

Your teammates see **In a call** while you participate. Set your own call status and emoji in **Preferences → Audio & video**. Your regular status returns when you leave.

Open **Devices** to switch your microphone or camera. On a phone, find it under **More**. Browsers that expose speaker selection can switch audio output there too. Devices without browser speaker selection use the system output. Tap **Space** in the call window to mute or unmute. Hold **Space** to push to talk when muted or to mute temporarily when unmuted. Typing in the call chat keeps its usual keyboard behavior. [Browser audio output support](https://developer.mozilla.org/en-US/docs/Web/API/HTMLMediaElement/setSinkId)

Choose **Portrait blur** or **Standard blur** under **Devices → Camera background**. The browser downloads the effect on first use. Compatible devices run segmentation in a WebAssembly SIMD worker. This browser remembers your microphone, camera, speakers, mute state, camera state, and blur across calls. Voice calls start with the camera off.

To verify a deployment, join from two distinct member accounts and try each microphone and camera, screen sharing, annotations, and the call chat. Test from another network to exercise TURN. Hosts and channel managers can end a call or remove a participant.

## Record a call

Recording is off by default. To enable it, configure the S3 bucket and set `SSC_CALL_RECORDINGS=1`. Recordings appear as playable **Call recording** messages in the call thread and are subject to workspace retention. People with access to the conversation can play or download them.

One participant can record or save a recording at a time. Everyone sees a recording indicator. A recording stops after 10 minutes or when it approaches `SSC_UPLOAD_MAX_BYTES`, whichever comes first.

The recorder’s browser mixes the microphone and camera feeds it receives. When a screen is shared, it adds the shared display and its annotations alongside participant tiles. Screen sharing carries video only, so the file contains the microphones for audio. A paused or unavailable media feed can leave a gap. Keep the recording tab open and in the foreground until saving completes. The browser builds the recording in memory and uploads it to the app’s S3-backed attachment endpoint. With `SSC_S3_ONLY=1`, the server’s upload staging uses memory-backed storage. If upload fails, the app offers the browser’s local download as a recovery copy.
