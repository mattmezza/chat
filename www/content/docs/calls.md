## Run Videocalls

Voice and video messages work in the core app. Live calls use a separate [Videocalls v0.1.0 service](https://github.com/mattmezza/videocalls/tree/v0.1.0) for media over WebRTC. Deploy it with a reachable public media address, UDP range, and TURN endpoints. Configure its allowed origin to the exact Super Simple Chat URL. [Videocalls deployment guide](https://github.com/mattmezza/videocalls/blob/v0.1.0/docs/deployment.md)

| Setting | Purpose |
| --- | --- |
| `SSC_VIDEOCALLS_URL` | Control API origin, e.g. `https://calls.example.com:8443`. |
| `SSC_VIDEOCALLS_API_KEY` | Server-side Videocalls API key. |
| `SSC_VIDEOCALLS_SIGNAL_ORIGIN` | Browser-reachable signaling origin, e.g. `wss://calls.example.com:8443`. Use the origin before `/v1/signal`. |
| `SSC_VIDEOCALLS_CA_FILE` | Optional PEM bundle for a private control API CA. |

Keep the control key on the server and restrict access to the control API. Browser clients connect to the configured signaling origin. Super Simple Chat checks channel membership before creating short-lived join credentials and supports one signaling origin per installation.

## Verify calling

Join a call from two distinct member accounts. Check both microphones and cameras, then try sharing and annotating a screen. Check one connection from a different network to verify TURN. Call hosts and channel managers can end a call or remove a participant.

Recordings are captured in the browser and saved as attachments. They share the same upload ceiling as files. Let participants know before recording. Choose the media, TURN, and recording storage regions explicitly when placement matters.
