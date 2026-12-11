package com.zjdesk.remote;

import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.util.Log;

import org.json.JSONException;
import org.json.JSONObject;
import org.webrtc.DataChannel;
import org.webrtc.IceCandidate;
import org.webrtc.MediaConstraints;
import org.webrtc.MediaStream;
import org.webrtc.PeerConnection;
import org.webrtc.PeerConnectionFactory;
import org.webrtc.RtpTransceiver;
import org.webrtc.RTCStats;
import org.webrtc.SdpObserver;
import org.webrtc.SessionDescription;
import org.webrtc.VideoSink;
import org.webrtc.VideoTrack;

import java.nio.ByteBuffer;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import java.util.Map;
import java.util.UUID;
import java.util.concurrent.TimeUnit;

import okhttp3.OkHttpClient;
import okhttp3.Request;
import okhttp3.Response;
import okhttp3.WebSocket;
import okhttp3.WebSocketListener;

final class RemoteSession {
    interface Listener {
        void state(String status, boolean connected, boolean showDesktop, boolean controlling);
        void statistics(int width, int height, double decodedFps, long received, long lost);
    }

    private static final String TAG = "ZJdeskRemote";
    private static final long LAN_PROBE_MS = 3000;
    private static final long SIGNALING_TIMEOUT_MS = 15000;
    private static final long PICTURE_STALL_MS = 3000;
    private static final long PICTURE_RECONNECT_MS = 12000;
    private static final long DIAGNOSTICS_INTERVAL_MS = 5000;
    private final Handler main = new Handler(Looper.getMainLooper());
    private final OkHttpClient http = new OkHttpClient.Builder()
            .pingInterval(15, TimeUnit.SECONDS).build();
    private final PeerConnectionFactory factory;
    private final VideoSink video;
    private final Listener listener;
    private final List<IceCandidate> remoteIce = new ArrayList<>();
    private final List<IceCandidate> localIce = new ArrayList<>();
    private final Runnable signalingTimeout = () -> signalingFailed("连接电脑超时，请检查地址和网络");
    private final Runnable timeout = () -> finish("连接超时，请确认电脑已允许控制且媒体线路可达");
    private final Runnable collect = this::collectStats;
    private final Runnable checkPicture = this::checkPicture;
    private final Runnable reconnectTimeout = () -> finish("画面中断，重新连接超时");
    private WebSocket socket;
    private Request fallbackRequest;
    private PeerConnection peer;
    private DataChannel control;
    private VideoTrack track;
    private List<String> mediaIds = Collections.emptyList();
    private String pairingCode, room, remoteId, requestId, stream, epoch;
    private boolean registered, remoteDescriptionSet, localDescriptionSent;
    private boolean pictureReady, pictureStalled, reconnectAttempted, waitingForRoomRelease;
    private boolean inputFailurePending, diagnosticsSupported;
    private String iceState, connectionState;
    private JSONObject diagnosticsStats;
    private long mediaStartedAt, diagnosticsAt, diagnosticsSentAt, framesPresented, lastFramesPresented;
    private int revision;
    private long sequence, lastStatsAt, lastDecoded, statsMissingUntil, lastPictureAt;

    RemoteSession(PeerConnectionFactory factory, VideoSink video, Listener listener) {
        this.factory = factory;
        this.video = video;
        this.listener = listener;
    }

    void connect(String address, String code) {
        beginConnection(request(address), null, code, "正在连接电脑…");
    }

    void connectAutomatically(String lanAddress, String tailscaleAddress, String code) {
        beginConnection(request(lanAddress), request(tailscaleAddress), code, "正在通过局域网连接…");
    }

    private static Request request(String address) {
        Request request = new Request.Builder().url(address).build();
        if (!request.url().username().isEmpty() || !request.url().password().isEmpty())
            throw new IllegalArgumentException("服务地址不能包含账号或密码");
        return request;
    }

    private void beginConnection(Request request, Request fallback, String code, String status) {
        finish("");
        pairingCode = code;
        fallbackRequest = fallback;
        startSignaling(request, status);
    }

    private void startSignaling(Request request, String status) {
        socket = http.newWebSocket(request, new WebSocketListener() {
            @Override public void onOpen(WebSocket ws, Response response) {
                main.post(() -> {
                    if (ws == socket) send("register_remote", json("name", "Android"));
                });
            }

            @Override public void onMessage(WebSocket ws, String text) {
                if (text.length() > 262144) return;
                main.post(() -> {
                    if (ws != socket) return;
                    try {
                        receive(new JSONObject(text));
                    } catch (JSONException e) {
                        finish("收到无法解析的信令");
                    }
                });
            }

            @Override public void onClosing(WebSocket ws, int code, String reason) {
                main.post(() -> {
                    if (ws == socket) signalingFailed("服务已断开");
                });
            }

            @Override public void onFailure(WebSocket ws, Throwable error, Response response) {
                main.post(() -> {
                    if (ws == socket) {
                        Log.w(TAG, "Signaling connection failed: " + error.getClass().getSimpleName());
                        signalingFailed("无法连接电脑，请检查地址和网络");
                    }
                });
            }
        });
        listener.state(status, true, false, false);
        main.postDelayed(signalingTimeout, fallbackRequest == null ? SIGNALING_TIMEOUT_MS : LAN_PROBE_MS);
    }

    private void signalingFailed(String reason) {
        if (fallbackRequest == null) {
            finish(reason);
            return;
        }
        Request fallback = fallbackRequest;
        fallbackRequest = null;
        main.removeCallbacks(signalingTimeout);
        socket.cancel();
        startSignaling(fallback, "正在通过 Tailscale 连接…");
    }

    void disconnect() {
        finish("已断开");
    }

    void dispose() {
        finish("");
        http.dispatcher().executorService().shutdown();
        http.connectionPool().evictAll();
    }

    private void receive(JSONObject envelope) throws JSONException {
        if (envelope.optInt("version") != 1) return;
        String type = envelope.getString("type");
        JSONObject data = envelope.getJSONObject("payload");
        switch (type) {
            case "remote_registered":
                if (!registered) {
                    registered = true;
                    fallbackRequest = null;
                    main.removeCallbacks(signalingTimeout);
                    pair();
                }
                return;
            case "remote_paired":
                if (room != null || !data.optBoolean("controller")) return;
                room = data.getString("roomId");
                remoteId = data.getJSONArray("peers").getJSONObject(0).getString("peerId");
                diagnosticsSupported = data.optBoolean("androidDiagnostics");
                send("control", json("action", "capabilities", "control", false, "maximumFps", 60));
                return;
            case "remote_ready":
                if (waitingForRoomRelease) {
                    waitingForRoomRelease = false;
                    main.removeCallbacks(reconnectTimeout);
                    pair();
                    return;
                }
                finish("电脑已结束连接");
                return;
            case "peer_left":
                finish("电脑已结束连接");
                return;
            case "error":
                String code = data.optString("code");
                finish(switch (code) {
                    case "remote_unavailable", "invalid_remote_code" -> "校验码无效或电脑尚未开启 Android 连接";
                    case "remote_busy" -> "电脑正在使用另一个远控会话";
                    default -> "电脑服务返回错误（" + code + "）";
                });
                return;
            default:
                break;
        }
        if (remoteId == null || !remoteId.equals(data.optString("fromPeerId"))) return;
        if ("control".equals(type)) {
            String action = data.optString("action");
            if ("capabilities".equals(action) && requestId == null) {
                if (!data.optBoolean("control")) {
                    // The desktop may still be stopping the previous capture pipeline.
                    if (reconnectAttempted) {
                        listener.state("正在等待电脑重新开启共享…", true, false, false);
                    } else {
                        finish("电脑当前不支持远程输入");
                    }
                    return;
                }
                requestId = UUID.randomUUID().toString().replace("-", "");
                send("control", json("action", "request", "requestId", requestId));
                listener.state("正在等待电脑授权。如电脑提示确认，请点击「允许控制」", true, false, false);
                main.removeCallbacks(timeout);
                main.postDelayed(timeout, 65000);
            } else if ("revoke".equals(action) && requestId != null
                    && requestId.equals(data.optString("requestId"))) {
                finish("电脑已拒绝或收回控制");
            }
        } else if ("share".equals(type)) {
            String action = data.optString("action");
            String id = data.optString("streamId");
            if ("start".equals(action) && requestId != null && stream == null && !id.isEmpty()) {
                stream = id;
                openMedia();
            } else if (stream != null && stream.equals(id)) {
                if ("profile".equals(action)) {
                    revision = data.optInt("revision");
                    statsMissingUntil = SystemClock.elapsedRealtime() + 2000;
                } else if ("stop".equals(action)) {
                    finish("电脑已停止共享");
                }
            }
        } else if (peer != null && stream.equals(data.optString("streamId"))) {
            if ("offer".equals(type)) answer(data.getString("sdp"));
            if ("ice".equals(type)) {
                int line = data.getInt("sdpMLineIndex");
                IceCandidate candidate = new IceCandidate(null, line, data.getString("candidate"));
                if (remoteDescriptionSet) addRemoteIce(candidate);
                else if (remoteIce.size() < 256) remoteIce.add(candidate);
            }
        }
    }

    private void openMedia() {
        PeerConnection.RTCConfiguration settings =
                new PeerConnection.RTCConfiguration(Collections.emptyList());
        settings.sdpSemantics = PeerConnection.SdpSemantics.UNIFIED_PLAN;
        settings.bundlePolicy = PeerConnection.BundlePolicy.MAXBUNDLE;
        String current = stream;
        mediaStartedAt = SystemClock.elapsedRealtime();
        sendDiagnostics("media_start");
        peer = factory.createPeerConnection(settings, new PeerConnection.Observer() {
            @Override public void onSignalingChange(PeerConnection.SignalingState state) {}
            @Override public void onIceConnectionChange(PeerConnection.IceConnectionState state) {
                main.post(() -> {
                    if (!current.equals(stream)) return;
                    iceState = state.name();
                    sendDiagnostics("ice");
                });
            }
            @Override public void onIceConnectionReceivingChange(boolean receiving) {}
            @Override public void onIceGatheringChange(PeerConnection.IceGatheringState state) {}
            @Override public void onIceCandidatesRemoved(IceCandidate[] candidates) {}
            @Override public void onAddStream(MediaStream unused) {}
            @Override public void onRemoveStream(MediaStream unused) {}
            @Override public void onRenegotiationNeeded() {}

            @Override public void onConnectionChange(PeerConnection.PeerConnectionState state) {
                main.post(() -> {
                    if (!current.equals(stream)) return;
                    connectionState = state.name();
                    sendDiagnostics("connection");
                    if (state == PeerConnection.PeerConnectionState.FAILED)
                        finish("媒体连接失败，请确认电脑与手机网络互通");
                });
            }

            @Override public void onIceCandidate(IceCandidate candidate) {
                main.post(() -> {
                    if (!current.equals(stream)) return;
                    if (localDescriptionSent) sendIce(candidate);
                    else localIce.add(candidate);
                });
            }

            @Override public void onTrack(RtpTransceiver transceiver) {
                if (transceiver.getReceiver().track() instanceof VideoTrack incoming)
                    main.post(() -> {
                        if (!current.equals(stream) || track != null) return;
                        track = incoming;
                        track.addSink(video);
                    });
            }

            @Override public void onDataChannel(DataChannel channel) {
                main.post(() -> {
                    if (!current.equals(stream) || control != null || !"zjdesk-control".equals(channel.label())) {
                        channel.dispose();
                        return;
                    }
                    control = channel;
                    observeControl(channel);
                });
            }
        });
        if (peer == null) {
            finish("无法启动 WebRTC");
            return;
        }
        listener.state("电脑已同意，正在接收画面…", true, false, false);
        main.postDelayed(collect, 1000);
    }

    private void answer(String sdp) {
        if (remoteDescriptionSet || !mediaIds.isEmpty()) return;
        mediaIds = new ArrayList<>();
        for (String line : sdp.split("\\r?\\n")) {
            if (line.startsWith("m=")) mediaIds.add(null);
            else if (line.startsWith("a=mid:") && !mediaIds.isEmpty())
                mediaIds.set(mediaIds.size() - 1, line.substring(6));
        }
        PeerConnection active = peer;
        active.setRemoteDescription(new SdpStep(active) {
            @Override public void onSetSuccess() {
                whileActive(() -> {
                    remoteDescriptionSet = true;
                    remoteIce.forEach(RemoteSession.this::addRemoteIce);
                    remoteIce.clear();
                    active.createAnswer(new SdpStep(active) {
                        @Override public void onCreateSuccess(SessionDescription description) {
                            whileActive(() -> active.setLocalDescription(new SdpStep(active) {
                                @Override public void onSetSuccess() {
                                    whileActive(() -> {
                                        send("answer", json("streamId", stream, "sdp", description.description));
                                        localDescriptionSent = true;
                                        localIce.forEach(RemoteSession.this::sendIce);
                                        localIce.clear();
                                    });
                                }
                            }, description));
                        }
                    }, new MediaConstraints());
                });
            }
        }, new SessionDescription(SessionDescription.Type.OFFER, sdp));
    }

    private void addRemoteIce(IceCandidate candidate) {
        int index = candidate.sdpMLineIndex;
        if (index >= 0 && index < mediaIds.size())
            peer.addIceCandidate(new IceCandidate(mediaIds.get(index), index, candidate.sdp));
    }

    private void sendIce(IceCandidate candidate) {
        send("ice", json("streamId", stream, "sdpMLineIndex", candidate.sdpMLineIndex, "candidate", candidate.sdp));
    }

    private void observeControl(DataChannel channel) {
        channel.registerObserver(new DataChannel.Observer() {
            @Override public void onBufferedAmountChange(long previousAmount) {}
            @Override public void onStateChange() {
                DataChannel.State state = channel.state();
                if (state == DataChannel.State.CLOSED)
                    main.post(() -> {
                        if (channel == control) finish("远程输入通道已关闭");
                    });
            }

            @Override public void onMessage(DataChannel.Buffer buffer) {
                if (buffer.binary || buffer.data.remaining() > 65536) return;
                String text = StandardCharsets.UTF_8.decode(buffer.data).toString();
                main.post(() -> {
                    if (channel != control) return;
                    try {
                        JSONObject message = new JSONObject(text);
                        if ("ping".equals(message.optString("_zjdeskProbe"))) {
                            sendData(json("_zjdeskProbe", "pong", "sequence", message.getString("sequence")));
                        } else if (epoch == null && "grant".equals(message.optString("action"))
                                && requestId.equals(message.optString("requestId"))
                                && message.optString("epoch").matches("[1-9][0-9]{0,19}")) {
                            epoch = message.getString("epoch");
                            main.removeCallbacks(timeout);
                            lastPictureAt = SystemClock.elapsedRealtime();
                            sendDiagnostics("grant");
                            listener.state("正在等待首帧画面…", true, true, false);
                            main.postDelayed(checkPicture, PICTURE_STALL_MS);
                        }
                    } catch (JSONException ignored) {
                        // Unknown or incomplete data channel messages do not affect the grant.
                    }
                });
            }
        });
    }

    void input(JSONObject event) {
        if (epoch == null || control == null || inputFailurePending) return;
        String kind = event.optString("kind");
        boolean release = ("button".equals(kind) || "key".equals(kind))
                && !event.optBoolean("pressed", true);
        if (!pictureReady && !release) return;
        boolean move = "move".equals(kind);
        if (move && control.bufferedAmount() > 8192) return;
        try {
            event.put("action", "input");
            event.put("epoch", epoch);
            event.put("sequence", Long.toString(++sequence));
        } catch (JSONException e) {
            throw new IllegalStateException(e);
        }
        if (!sendData(event) && !move) {
            inputFailurePending = true;
            DataChannel active = control;
            // A pause notification can send releases while the Activity updates its state.
            main.post(() -> {
                if (control == active) finish("远程输入发送失败，连接已断开");
            });
        }
    }

    void picturePresented() {
        if (epoch == null) return;
        long now = SystemClock.elapsedRealtime();
        long previousPictureAt = lastPictureAt;
        lastPictureAt = now;
        ++framesPresented;
        if (!pictureReady) {
            if (framesPresented == 1) sendDiagnostics("first_frame", now - previousPictureAt);
            else if (pictureStalled) sendDiagnostics("recovered", now - previousPictureAt);
            pictureReady = true;
            pictureStalled = false;
            listener.state("正在控制电脑", true, true, true);
        }
    }

    private void checkPicture() {
        if (epoch == null) return;
        long age = SystemClock.elapsedRealtime() - lastPictureAt;
        if (age >= PICTURE_RECONNECT_MS) {
            if (reconnectAttempted) {
                finish("重新连接后仍收不到画面，请检查电脑共享和网络后再连接");
                return;
            }
            sendDiagnostics("reconnect");
            reconnectAttempted = true;
            waitingForRoomRelease = true;
            // Wait for the server to release the old room before pairing again.
            send("disconnect_remote", json());
            resetMedia();
            listener.state("画面中断，正在重新连接…", true, false, false);
            main.postDelayed(reconnectTimeout, SIGNALING_TIMEOUT_MS);
            return;
        }
        if (age >= PICTURE_STALL_MS && !pictureStalled) {
            pictureStalled = true;
            pictureReady = false;
            sendDiagnostics("stall");
            listener.state("画面已暂停，正在等待恢复…", true, true, false);
        }
        main.postDelayed(checkPicture, 1000);
    }

    private void pair() {
        send("connect_remote", json("code", pairingCode));
        main.postDelayed(timeout, SIGNALING_TIMEOUT_MS);
    }

    private void collectStats() {
        PeerConnection active = peer;
        if (active == null) return;
        active.getStats(report -> main.post(() -> {
            if (peer != active) return;
            long now = SystemClock.elapsedRealtime();
            Map<String, Object> videoFields = Collections.emptyMap();
            double decodedFps = -1;
            Map<String, RTCStats> reportStats = report.getStatsMap();
            for (RTCStats stats : reportStats.values()) {
                Map<String, Object> fields = stats.getMembers();
                if (!"inbound-rtp".equals(stats.getType()) || !"video".equals(fields.get("kind"))) continue;
                videoFields = fields;
                long decoded = number(fields, "framesDecoded", 0);
                long elapsed = now - lastStatsAt;
                long received = number(fields, "packetsReceived", -1);
                long lost = number(fields, "packetsLost", -1);
                if (lastStatsAt > 0 && elapsed > 0 && decoded >= lastDecoded) {
                    decodedFps = Math.min(240, (decoded - lastDecoded) * 1000.0 / elapsed);
                    listener.statistics((int) number(fields, "frameWidth", 0),
                            (int) number(fields, "frameHeight", 0), decodedFps, received, lost);
                    if (revision > 0 && now >= statsMissingUntil)
                        send("share", json("action", "stats", "streamId", stream, "revision", revision,
                                "fps", decodedFps, "packetsReceived", received, "packetsLost", lost));
                }
                lastDecoded = decoded;
                lastStatsAt = now;
                break;
            }
            if (diagnosticsSupported) collectDiagnostics(reportStats, videoFields, now, decodedFps);
            main.postDelayed(collect, 1000);
        }));
    }

    private void collectDiagnostics(Map<String, RTCStats> report, Map<String, Object> fields,
            long now, double decodedFps) {
        JSONObject stats = json(
                "width", fields.get("frameWidth"), "height", fields.get("frameHeight"),
                "framesReceived", fields.get("framesReceived"), "framesDecoded", fields.get("framesDecoded"),
                "framesDropped", fields.get("framesDropped"), "keyFramesDecoded", fields.get("keyFramesDecoded"),
                "packetsReceived", fields.get("packetsReceived"), "packetsLost", fields.get("packetsLost"),
                "bytesReceived", fields.get("bytesReceived"), "jitterMs", milliseconds(fields.get("jitter")),
                "framesPresented", framesPresented,
                "decodedFps", decodedFps >= 0 ? decodedFps : null,
                "presentedFps", diagnosticsAt > 0 && now > diagnosticsAt
                        ? (framesPresented - lastFramesPresented) * 1000.0 / (now - diagnosticsAt) : null);
        RTCStats transport = report.get(fields.get("transportId"));
        if (transport != null) {
            RTCStats pair = report.get(transport.getMembers().get("selectedCandidatePairId"));
            if (pair != null) {
                Map<String, Object> pairFields = pair.getMembers();
                addDiagnosticsPath(report, pairFields, stats);
            }
        }
        diagnosticsStats = stats;
        diagnosticsAt = now;
        lastFramesPresented = framesPresented;
        if (now - diagnosticsSentAt >= DIAGNOSTICS_INTERVAL_MS) {
            diagnosticsSentAt = now;
            sendDiagnostics("sample");
        }
    }

    private static void addDiagnosticsPath(Map<String, RTCStats> report,
            Map<String, Object> pair, JSONObject stats) {
        RTCStats local = report.get(pair.get("localCandidateId"));
        RTCStats remote = report.get(pair.get("remoteCandidateId"));
        try {
            stats.put("roundTripTimeMs", milliseconds(pair.get("currentRoundTripTime")));
            if (local != null) stats.put("localCandidateType", local.getMembers().get("candidateType"));
            if (remote != null) stats.put("remoteCandidateType", remote.getMembers().get("candidateType"));
        } catch (JSONException e) {
            throw new IllegalStateException(e);
        }
    }

    private static Double milliseconds(Object value) {
        if (!(value instanceof Number number) || !Double.isFinite(number.doubleValue())) return null;
        return number.doubleValue() * 1000.0;
    }

    private void sendDiagnostics(String event) {
        sendDiagnostics(event, lastPictureAt == 0 ? null : SystemClock.elapsedRealtime() - lastPictureAt);
    }

    private void sendDiagnostics(String event, Long pictureAge) {
        if (!diagnosticsSupported || stream == null) return;
        long now = SystemClock.elapsedRealtime();
        send("android_diagnostics", json("streamId", stream, "event", event, "revision", revision,
                "elapsedMs", now - mediaStartedAt, "pictureAgeMs", pictureAge,
                "statsAgeMs", diagnosticsAt == 0 ? null : now - diagnosticsAt,
                "iceState", iceState, "connectionState", connectionState, "stats", diagnosticsStats));
    }

    private static long number(Map<String, Object> fields, String key, long fallback) {
        return fields.get(key) instanceof Number value ? value.longValue() : fallback;
    }

    private boolean sendData(JSONObject message) {
        return control != null && control.state() == DataChannel.State.OPEN
                && control.send(new DataChannel.Buffer(ByteBuffer.wrap(
                        message.toString().getBytes(StandardCharsets.UTF_8)), false));
    }

    private void send(String type, JSONObject payload) {
        if (socket == null) return;
        if (room != null) {
            try {
                payload.put("roomId", room);
            } catch (JSONException e) {
                throw new IllegalStateException(e);
            }
        }
        socket.send(json("version", 1, "type", type, "payload", payload).toString());
    }

    private void finish(String reason) {
        sendDiagnostics("ended");
        fallbackRequest = null;
        main.removeCallbacks(signalingTimeout);
        main.removeCallbacks(reconnectTimeout);
        if (socket != null) {
            WebSocket old = socket;
            socket = null;
            if (!registered) old.cancel();
            else old.close(1000, "");
        }
        pairingCode = null;
        registered = reconnectAttempted = waitingForRoomRelease = false;
        resetMedia();
        if (!reason.isEmpty()) listener.state(reason, false, false, false);
    }

    private void resetMedia() {
        epoch = null;
        pictureReady = pictureStalled = false;
        inputFailurePending = false;
        main.removeCallbacks(timeout);
        main.removeCallbacks(collect);
        main.removeCallbacks(checkPicture);
        if (track != null) {
            track.removeSink(video);
            track = null;
        }
        if (control != null) {
            control.unregisterObserver();
            control.dispose();
            control = null;
        }
        if (peer != null) {
            peer.dispose();
            peer = null;
        }
        remoteIce.clear();
        localIce.clear();
        mediaIds = Collections.emptyList();
        room = remoteId = requestId = stream = null;
        remoteDescriptionSet = localDescriptionSent = diagnosticsSupported = false;
        iceState = connectionState = null;
        diagnosticsStats = null;
        mediaStartedAt = diagnosticsAt = diagnosticsSentAt = framesPresented = lastFramesPresented = 0;
        revision = 0;
        sequence = lastStatsAt = lastDecoded = statsMissingUntil = lastPictureAt = 0;
    }

    static JSONObject json(Object... pairs) {
        JSONObject result = new JSONObject();
        try {
            for (int i = 0; i < pairs.length; i += 2)
                result.put((String) pairs[i], pairs[i + 1]);
            return result;
        } catch (JSONException e) {
            throw new IllegalArgumentException(e);
        }
    }

    private abstract class SdpStep implements SdpObserver {
        private final PeerConnection active;
        SdpStep(PeerConnection active) { this.active = active; }
        void whileActive(Runnable action) { main.post(() -> { if (peer == active) action.run(); }); }
        @Override public void onCreateSuccess(SessionDescription description) {}
        @Override public void onSetSuccess() {}
        @Override public void onCreateFailure(String error) { failed(error); }
        @Override public void onSetFailure(String error) { failed(error); }
        private void failed(String error) {
            Log.w(TAG, "WebRTC negotiation failed: " + error);
            whileActive(() -> finish("电脑与手机的视频协商失败"));
        }
    }
}
