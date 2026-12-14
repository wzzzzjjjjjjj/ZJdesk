package com.zjdesk.remote;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.res.ColorStateList;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.RippleDrawable;
import android.graphics.drawable.StateListDrawable;
import android.graphics.Color;
import android.graphics.RectF;
import android.media.MediaCodecList;
import android.media.MediaFormat;
import android.os.Build;
import android.os.Bundle;
import android.os.SystemClock;
import android.text.InputFilter;
import android.text.InputType;
import android.util.Log;
import android.view.InputDevice;
import android.view.Gravity;
import android.view.KeyCharacterMap;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.View;
import android.view.ViewConfiguration;
import android.view.WindowInsets;
import android.view.WindowManager;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputMethodManager;
import android.widget.Button;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.RadioButton;
import android.widget.RadioGroup;
import android.widget.ScrollView;
import android.widget.TextView;

import org.webrtc.DefaultVideoDecoderFactory;
import org.webrtc.EglBase;
import org.webrtc.EglRenderer;
import org.webrtc.GlRectDrawer;
import org.webrtc.PeerConnectionFactory;
import org.webrtc.SoftwareVideoDecoderFactory;
import org.webrtc.VideoDecoderFactory;

import java.net.URI;
import java.net.URISyntaxException;
import java.util.HashSet;
import java.util.Locale;
import java.util.Set;
import java.util.concurrent.atomic.AtomicInteger;

public final class RemoteActivity extends Activity implements RemoteSession.Listener {
    private static final int QT_SPECIAL = 0x01000000;
    private static final float MAX_ZOOM = 4;
    private static final int DEFAULT_PORT = 8765;
    private static final String CONNECTION_HINT = "在电脑端选择「允许 Android 连接」";
    private enum Gesture { NONE, TAP, DRAG, TWO_FINGERS, ZOOM, SCROLL, PAN, IGNORE }
    private final AtomicInteger rendered = new AtomicInteger();
    private final Set<Integer> pressedKeys = new HashSet<>();
    private final RectF videoBounds = new RectF();
    private EglBase egl;
    private EglRenderer renderer;
    private PeerConnectionFactory factory;
    private RemoteSession session;
    private EditText address, port;
    private LinearLayout manualFields;
    private RadioGroup computers;
    private RadioButton linux, manual;
    private ScrollView connectionPage;
    private FrameLayout operationPage;
    private Button connectButton, rightButton;
    private TextView connectionStatus, quality, pictureStatus;
    private FrameLayout video;
    private SurfaceView videoSurface;
    private RemoteKeyboard remoteKeyboard;
    private boolean remoteImeVisible;
    private AlertDialog keyboardDialog;
    private boolean connected, controlling, rightClick, pressed;
    private volatile int videoWidth, videoHeight;
    private int pressedButton;
    private double lastX, lastY;
    private long lastMove, lastReport;
    private int lastPresentedFrame, lastReportedFrame;
    private Gesture gesture = Gesture.NONE;
    private float touchSlop, downX, downY, span, midpointX, midpointY, wheelDistance;
    private float zoom = 1, offsetX, offsetY;

    @Override protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        PeerConnectionFactory.initialize(PeerConnectionFactory.InitializationOptions
                .builder(getApplicationContext()).createInitializationOptions());
        egl = EglBase.create();
        renderer = new EglRenderer("ZJdesk");
        renderer.init(egl.getEglBaseContext(), EglBase.CONFIG_PLAIN, new GlRectDrawer());
        renderer.addRenderListener(time -> {
            rendered.incrementAndGet();
            runOnUiThread(this::checkPresentedFrame);
        });
        factory = PeerConnectionFactory.builder()
                .setVideoDecoderFactory(videoDecoderFactory())
                .createPeerConnectionFactory();
        buildView();
        session = new RemoteSession(factory, frame -> {
            if (frame.getRotatedWidth() != videoWidth || frame.getRotatedHeight() != videoHeight) {
                int width = frame.getRotatedWidth();
                int height = frame.getRotatedHeight();
                runOnUiThread(() -> setVideoSize(width, height));
            }
            renderer.onFrame(frame);
        }, this);
    }

    private VideoDecoderFactory videoDecoderFactory() {
        // The Goldfish virtual codec stalls on large VP9 screen updates at 1080p60.
        MediaFormat format = MediaFormat.createVideoFormat(MediaFormat.MIMETYPE_VIDEO_VP9, 1920, 1080);
        String decoder = new MediaCodecList(MediaCodecList.REGULAR_CODECS).findDecoderForFormat(format);
        if ("c2.goldfish.vp9.decoder".equals(decoder)) return new SoftwareVideoDecoderFactory();
        return new DefaultVideoDecoderFactory(egl.getEglBaseContext());
    }

    private void buildView() {
        touchSlop = ViewConfiguration.get(this).getScaledTouchSlop();
        FrameLayout root = new FrameLayout(this);
        connectionPage = new ScrollView(this);
        connectionPage.setFillViewport(true);
        getWindow().setStatusBarColor(0xff102335);
        getWindow().setNavigationBarColor(0xff123442);
        connectionPage.setBackground(new GradientDrawable(GradientDrawable.Orientation.TOP_BOTTOM,
                new int[]{0xff102335, 0xff185462, 0xff123442}));
        FrameLayout center = new FrameLayout(this);
        connectionPage.addView(center);
        LinearLayout form = new LinearLayout(this);
        form.setOrientation(LinearLayout.VERTICAL);
        form.setFocusableInTouchMode(true);
        form.setPadding(dp(22), dp(26), dp(22), dp(22));
        form.setBackground(panel(Color.WHITE, 24));
        form.setElevation(dp(6));
        int screenWidth = getResources().getConfiguration().smallestScreenWidthDp;
        int formWidth = Math.min((screenWidth > 0 ? screenWidth : 360) - 32, 440);
        FrameLayout.LayoutParams formSize = new FrameLayout.LayoutParams(dp(formWidth), -2, Gravity.CENTER);
        formSize.setMargins(0, dp(16), 0, dp(16));
        center.addView(form, formSize);

        TextView brand = new TextView(this);
        brand.setText("ZJdesk");
        brand.setTextColor(0xff117768);
        brand.setTextSize(17);
        brand.setTypeface(null, Typeface.BOLD);
        brand.setPadding(0, 0, 0, dp(12));
        form.addView(brand);
        TextView title = new TextView(this);
        title.setText("连接电脑");
        title.setTextColor(0xff122531);
        title.setTextSize(28);
        title.setTypeface(null, Typeface.BOLD);
        form.addView(title);
        connectionStatus = new TextView(this);
        connectionStatus.setText(CONNECTION_HINT);
        connectionStatus.setTextColor(0xff516a7d);
        connectionStatus.setPadding(0, dp(6), 0, dp(14));
        connectionStatus.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
        form.addView(connectionStatus);

        computers = new RadioGroup(this);
        computers.setContentDescription("选择电脑");
        form.addView(computers);
        RadioButton windows = choice(computers, "ZG（Windows）");
        linux = choice(computers, "AS-24000470（Linux）");
        manual = choice(computers, "手动输入");
        computers.check(windows.getId());

        manualFields = new LinearLayout(this);
        manualFields.setOrientation(LinearLayout.VERTICAL);
        manualFields.setVisibility(View.GONE);
        form.addView(manualFields);
        address = field(manualFields, "电脑 IP", "例如 192.168.1.10",
                InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_URI, EditorInfo.IME_ACTION_NEXT);
        port = field(manualFields, "端口", Integer.toString(DEFAULT_PORT),
                InputType.TYPE_CLASS_NUMBER, EditorInfo.IME_ACTION_GO);
        port.setFilters(new InputFilter[]{new InputFilter.LengthFilter(5)});
        address.setNextFocusForwardId(port.getId());
        port.setOnEditorActionListener((view, action, event) -> {
            if (action != EditorInfo.IME_ACTION_GO || connected) return false;
            connect();
            return true;
        });
        loadEndpoint();
        computers.setOnCheckedChangeListener((group, id) -> selectionChanged());
        connectButton = button("连接", () -> {
            if (connected) session.disconnect();
            else connect();
        });
        connectButton.setBackground(new RippleDrawable(ColorStateList.valueOf(0x33ffffff),
                panel(0xff10786c, 14), null));
        connectButton.setTextColor(Color.WHITE);
        connectButton.setTextSize(17);
        connectButton.setTypeface(null, Typeface.BOLD);
        LinearLayout.LayoutParams connectSize = new LinearLayout.LayoutParams(-1, dp(52));
        connectSize.topMargin = dp(22);
        form.addView(connectButton, connectSize);
        root.addView(connectionPage);

        operationPage = new FrameLayout(this);
        operationPage.setBackgroundColor(Color.BLACK);
        // Keep input in viewport coordinates while the compositor scales the video layer.
        video = new FrameLayout(this);
        videoSurface = new SurfaceView(this);
        videoSurface.setVisibility(View.GONE);
        video.addView(videoSurface, new FrameLayout.LayoutParams(-1, -1));
        videoSurface.getHolder().addCallback(new SurfaceHolder.Callback() {
            @Override public void surfaceCreated(SurfaceHolder holder) {
                lastPresentedFrame = rendered.get();
                renderer.createEglSurface(holder.getSurface());
            }

            @Override public void surfaceChanged(SurfaceHolder holder, int format, int width, int height) {}

            @Override public void surfaceDestroyed(SurfaceHolder holder) {
                java.util.concurrent.CountDownLatch done = new java.util.concurrent.CountDownLatch(1);
                renderer.releaseEglSurface(done::countDown);
                org.webrtc.ThreadUtils.awaitUninterruptibly(done);
                lastPresentedFrame = rendered.get();
            }
        });
        video.setContentDescription("远程桌面画面");
        video.setOnTouchListener((view, event) -> pointer(event));
        video.setOnGenericMotionListener((view, event) -> {
            if (!controlling || !event.isFromSource(InputDevice.SOURCE_MOUSE)
                    || !position(event.getX(), event.getY(), false)) return false;
            if (event.getActionMasked() == MotionEvent.ACTION_SCROLL)
                scroll(Math.round(event.getAxisValue(MotionEvent.AXIS_VSCROLL)));
            else if (event.getActionMasked() == MotionEvent.ACTION_HOVER_MOVE)
                sendPointer("move", 0, false);
            else return false;
            return true;
        });
        operationPage.addView(video, new FrameLayout.LayoutParams(-1, -1));
        video.addOnLayoutChangeListener((v, l, t, r, b, oldL, oldT, oldR, oldB) -> layoutVideo());

        remoteKeyboard = new RemoteKeyboard(this, this::sendText, this::tapAndroidKey);
        operationPage.addView(remoteKeyboard, new FrameLayout.LayoutParams(dp(1), dp(1), Gravity.BOTTOM));
        if (Build.VERSION.SDK_INT >= 30) {
            root.setOnApplyWindowInsetsListener((view, insets) -> {
                boolean visible = insets.isVisible(WindowInsets.Type.ime());
                if (remoteKeyboard.hasFocus()) {
                    if (remoteImeVisible && !visible) closeRemoteKeyboard();
                    else {
                        remoteImeVisible = visible;
                        operationPage.setPadding(0, 0, 0, insets.getInsets(WindowInsets.Type.ime()).bottom);
                    }
                }
                return insets;
            });
        }

        LinearLayout controls = new LinearLayout(this);
        rightButton = floatingButton("右键", () -> {
            releasePointer();
            if (!controlling) return;
            rightClick = !rightClick;
            updateRightButton();
        });
        controls.addView(rightButton);
        controls.addView(floatingButton("键盘", this::showTextInput));
        controls.addView(floatingButton("功能键", this::showKeys));
        controls.addView(floatingButton("断开", () -> session.disconnect()));
        FrameLayout.LayoutParams toolsSize = new FrameLayout.LayoutParams(-2, -2, Gravity.END | Gravity.BOTTOM);
        toolsSize.setMargins(dp(8), dp(8), dp(8), dp(8));
        operationPage.addView(controls, toolsSize);
        quality = new TextView(this);
        quality.setTextColor(Color.WHITE);
        quality.setTextSize(11);
        quality.setPadding(dp(8), dp(4), dp(8), dp(4));
        quality.setBackground(panel(0xb0243740, 10));
        quality.setVisibility(View.GONE);
        FrameLayout.LayoutParams qualitySize = new FrameLayout.LayoutParams(-2, -2, Gravity.START | Gravity.TOP);
        qualitySize.setMargins(dp(8), dp(8), dp(8), dp(8));
        operationPage.addView(quality, qualitySize);
        pictureStatus = new TextView(this);
        pictureStatus.setTextColor(Color.WHITE);
        pictureStatus.setPadding(dp(12), dp(8), dp(12), dp(8));
        pictureStatus.setBackground(panel(0xe0243740, 10));
        pictureStatus.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
        pictureStatus.setVisibility(View.GONE);
        operationPage.addView(pictureStatus, new FrameLayout.LayoutParams(-2, -2, Gravity.CENTER));
        operationPage.setVisibility(View.GONE);
        root.addView(operationPage);
        setContentView(root);
        form.requestFocus();
    }

    private TextView label(LinearLayout form, String title) {
        TextView label = new TextView(this);
        label.setText(title);
        label.setTextColor(0xff122531);
        label.setPadding(0, dp(10), 0, dp(4));
        form.addView(label);
        return label;
    }

    private RadioButton choice(RadioGroup group, String title) {
        RadioButton option = new RadioButton(this);
        option.setId(View.generateViewId());
        option.setText(title);
        option.setTextSize(16);
        option.setTextColor(0xff193349);
        option.setButtonTintList(ColorStateList.valueOf(0xff12786e));
        option.setPadding(dp(8), dp(12), dp(8), dp(12));
        option.setMinHeight(dp(56));
        GradientDrawable selected = panel(0xffe8f7f3, 14);
        selected.setStroke(dp(1), 0xff27978b);
        StateListDrawable rows = new StateListDrawable();
        rows.addState(new int[]{android.R.attr.state_checked}, selected);
        rows.addState(new int[]{}, panel(0xfff1f5f8, 14));
        option.setBackground(new RippleDrawable(ColorStateList.valueOf(0x1912786e), rows, null));
        RadioGroup.LayoutParams row = new RadioGroup.LayoutParams(-1, -2);
        row.topMargin = dp(8);
        group.addView(option, row);
        return option;
    }

    private void setChoicesEnabled(RadioGroup group, boolean enabled) {
        for (int index = 0; index < group.getChildCount(); ++index) {
            group.getChildAt(index).setEnabled(enabled);
        }
    }

    private EditText field(LinearLayout form, String title, String hint, int inputType, int imeAction) {
        EditText field = field(label(form, title), hint, inputType, imeAction);
        form.addView(field, new LinearLayout.LayoutParams(-1, dp(48)));
        return field;
    }

    private EditText field(TextView label, String hint, int inputType, int imeAction) {
        EditText field = new EditText(this);
        field.setId(View.generateViewId());
        label.setLabelFor(field.getId());
        field.setHint(hint);
        field.setSingleLine();
        field.setInputType(inputType);
        field.setImeOptions(imeAction | EditorInfo.IME_FLAG_NO_EXTRACT_UI);
        field.setSelectAllOnFocus(true);
        field.setTextSize(16);
        field.setPadding(dp(12), 0, dp(12), 0);
        field.setBackground(panel(0xffe9f1f5, 10));
        return field;
    }

    private GradientDrawable panel(int color, int radius) {
        GradientDrawable background = new GradientDrawable();
        background.setColor(color);
        background.setCornerRadius(dp(radius));
        return background;
    }

    private Button button(String title, Runnable clicked) {
        Button button = new Button(this);
        button.setText(title);
        button.setMinWidth(0);
        button.setMinimumWidth(0);
        button.setOnClickListener(view -> clicked.run());
        return button;
    }

    private Button floatingButton(String title, Runnable clicked) {
        Button button = button(title, clicked);
        button.setPadding(dp(10), 0, dp(10), 0);
        button.setBackground(panel(0xe6263943, 12));
        button.setTextColor(Color.WHITE);
        LinearLayout.LayoutParams size = new LinearLayout.LayoutParams(-2, dp(48));
        size.setMarginStart(dp(6));
        button.setLayoutParams(size);
        return button;
    }

    private void updateRightButton() {
        rightButton.setText(rightClick ? "右键就绪" : "右键");
        rightButton.setBackground(panel(rightClick ? 0xe6006670 : 0xe6263943, 12));
    }

    private int dp(int value) {
        return Math.round(getResources().getDisplayMetrics().density * value);
    }

    private void selectionChanged() {
        manualFields.setVisibility(manual.isChecked() ? View.VISIBLE : View.GONE);
        connectionStatus.setText(CONNECTION_HINT);
    }

    private String presetUrl(boolean tailscale) {
        String host = tailscale
                ? (linux.isChecked() ? "100.87.60.58" : "100.122.3.99")
                : (linux.isChecked() ? "10.11.47.137" : "10.11.48.27");
        return "ws://" + host + ":" + DEFAULT_PORT;
    }

    private void loadEndpoint() {
        String previous = getPreferences(MODE_PRIVATE).getString("address", "");
        port.setText(Integer.toString(DEFAULT_PORT));
        if (previous.isEmpty()) return;
        try {
            URI server = parseEndpoint(previous);
            int savedPort = server.getPort();
            if (savedPort < 0) savedPort = "wss".equals(server.getScheme()) ? 443
                    : previous.contains("://") ? 80 : DEFAULT_PORT;
            if (savedPort > 0 && savedPort <= 65535) port.setText(Integer.toString(savedPort));
            String tail = endpointPath(server);
            address.setText("ws".equals(server.getScheme()) && tail.isEmpty()
                    ? server.getHost() : server.getScheme() + "://" + server.getHost() + tail);
        } catch (URISyntaxException ignored) {
            address.setText(previous);
        }
    }

    private static String endpointPath(URI uri) {
        return uri.getRawPath() + (uri.getRawQuery() == null ? "" : "?" + uri.getRawQuery());
    }

    private static String endpointUrl(URI uri, int port) {
        return uri.getScheme() + "://" + uri.getHost().toLowerCase(Locale.ROOT) + ":" + port + endpointPath(uri);
    }

    private static int portNumber(String value) {
        return value.matches("[0-9]{1,5}") ? Integer.parseInt(value) : 0;
    }

    private static URI parseEndpoint(String input) throws URISyntaxException {
        boolean fullAddress = input.contains("://");
        String url = fullAddress ? input : "ws://" + input;
        URI parsed = new URI(url);
        if (parsed.getHost() == null && !fullAddress && input.indexOf(':') != input.lastIndexOf(':'))
            parsed = new URI("ws://[" + input + "]");
        if (parsed.getHost() == null || parsed.getRawUserInfo() != null || parsed.getFragment() != null
                || !("ws".equals(parsed.getScheme()) || "wss".equals(parsed.getScheme()))
                || (!fullAddress && !endpointPath(parsed).isEmpty()))
            throw new URISyntaxException(input, "Invalid computer address");
        return parsed;
    }

    private void connect() {
        if (!manual.isChecked()) {
            session.connectAutomatically(presetUrl(false), presetUrl(true));
            hideKeyboard();
            return;
        }
        String enteredAddress = address.getText().toString().trim();
        int number = portNumber(port.getText().toString().trim());
        URI server;
        try {
            server = parseEndpoint(enteredAddress);
        } catch (URISyntaxException invalid) {
            connectionStatus.setText(enteredAddress.isEmpty() ? "请输入电脑 IP" : "电脑 IP 无效，请检查后重试");
            address.requestFocus();
            return;
        }
        if (number < 1 || number > 65535) {
            connectionStatus.setText("请输入 1 到 65535 之间的端口");
            port.requestFocus();
            return;
        }
        if (server.getPort() >= 0 && server.getPort() != number) {
            connectionStatus.setText("电脑地址中的端口与端口栏不一致");
            port.requestFocus();
            return;
        }
        try {
            String url = endpointUrl(server, number);
            session.connect(url);
            getPreferences(MODE_PRIVATE).edit().putString("address", url).apply();
            hideKeyboard();
        } catch (IllegalArgumentException invalid) {
            connectionStatus.setText("电脑 IP 无效，请检查后重试");
            address.requestFocus();
        }
    }

    private void hideKeyboard() {
        getSystemService(InputMethodManager.class).hideSoftInputFromWindow(connectionPage.getWindowToken(), 0);
    }

    @Override public void state(
            String message, boolean isConnected, boolean showDesktop, boolean isControlling) {
        if (controlling && !isControlling) {
            releasePointer();
            for (int key : new HashSet<>(pressedKeys)) sendKey(key, false);
            gesture = Gesture.NONE;
            closeRemoteKeyboard();
            if (keyboardDialog != null) keyboardDialog.dismiss();
        }
        boolean pageChanged = (operationPage.getVisibility() == View.VISIBLE) != showDesktop;
        connected = isConnected;
        controlling = isControlling;
        Log.i("ZJdeskRemote", "Session state: " + message);
        connectionStatus.setText(message);
        connectButton.setText(connected ? "取消连接" : "连接");
        setChoicesEnabled(computers, !connected);
        address.setEnabled(!connected);
        port.setEnabled(!connected);
        if (pageChanged) {
            connectionPage.setVisibility(showDesktop ? View.GONE : View.VISIBLE);
            // Hiding only the parent can leave the Surface and its EGL buffers alive.
            videoSurface.setVisibility(showDesktop ? View.VISIBLE : View.GONE);
            operationPage.setVisibility(showDesktop ? View.VISIBLE : View.GONE);
            if (Build.VERSION.SDK_INT >= 30)
                getWindow().setSoftInputMode(showDesktop ? WindowManager.LayoutParams.SOFT_INPUT_ADJUST_NOTHING
                        : WindowManager.LayoutParams.SOFT_INPUT_ADJUST_UNSPECIFIED);
            updateFullscreen();
        }
        pictureStatus.setText(showDesktop && !controlling ? message : "");
        pictureStatus.setVisibility(showDesktop && !controlling ? View.VISIBLE : View.GONE);
        if (showDesktop) {
            getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        } else if (pageChanged || !connected) {
            closeRemoteKeyboard();
            if (keyboardDialog != null) keyboardDialog.dismiss();
            getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
            renderer.clearImage();
            quality.setVisibility(View.GONE);
            lastPresentedFrame = lastReportedFrame = rendered.get();
            videoWidth = videoHeight = 0;
            lastReport = 0;
            pressed = rightClick = false;
            gesture = Gesture.NONE;
            zoom = 1;
            offsetX = offsetY = 0;
            videoBounds.setEmpty();
            updateRightButton();
            pressedKeys.clear();
        }
    }

    @SuppressWarnings("deprecation")
    private void updateFullscreen() {
        getWindow().getDecorView().setSystemUiVisibility(operationPage.getVisibility() == View.VISIBLE
                ? View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY | View.SYSTEM_UI_FLAG_FULLSCREEN
                    | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
                    | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_LAYOUT_STABLE
                : 0);
    }

    @Override public void onWindowFocusChanged(boolean focused) {
        super.onWindowFocusChanged(focused);
        if (focused) updateFullscreen();
    }

    @Override public void onBackPressed() {
        if (remoteKeyboard.hasFocus()) closeRemoteKeyboard();
        else if (connected) session.disconnect();
        else super.onBackPressed();
    }

    void setVideoSize(int width, int height) {
        if (!connected || (videoWidth == width && videoHeight == height)) return;
        videoWidth = width;
        videoHeight = height;
        renderer.setLayoutAspectRatio((float) width / height);
        layoutVideo();
    }

    private void checkPresentedFrame() {
        // WebRTC calls the render listener after swapping a video buffer, never for clearImage.
        if (!videoSurface.isShown() || !videoSurface.getHolder().getSurface().isValid()) return;
        int frame = rendered.get();
        if (frame == lastPresentedFrame) return;
        lastPresentedFrame = frame;
        session.picturePresented();
    }

    private void layoutVideo() {
        int width = video.getWidth();
        int height = video.getHeight();
        if (videoWidth <= 0 || width <= 0 || height <= 0) return;
        float fit = Math.min((float) width / videoWidth, (float) height / videoHeight);
        float shownWidth = videoWidth * fit * zoom;
        float shownHeight = videoHeight * fit * zoom;
        float maxX = Math.max(0, (shownWidth - width) / 2);
        float maxY = Math.max(0, (shownHeight - height) / 2);
        offsetX = Math.max(-maxX, Math.min(maxX, offsetX));
        offsetY = Math.max(-maxY, Math.min(maxY, offsetY));
        float left = (width - shownWidth) / 2 + offsetX;
        float top = (height - shownHeight) / 2 + offsetY;
        videoBounds.set(left, top, left + shownWidth, top + shownHeight);
        videoSurface.setScaleX(shownWidth / width);
        videoSurface.setScaleY(shownHeight / height);
        videoSurface.setTranslationX(offsetX);
        videoSurface.setTranslationY(offsetY);
    }

    @Override public void statistics(int width, int height, double decodedFps, long received, long lost) {
        long now = SystemClock.elapsedRealtime();
        int frame = rendered.get();
        int count = frame - lastReportedFrame;
        lastReportedFrame = frame;
        if (lastReport > 0 && now > lastReport && width > 0 && height > 0) {
            double outputFps = count * 1000.0 / (now - lastReport);
            String label = String.format(Locale.ROOT, "%d×%d · 显示 %.1f fps", width, height, outputFps);
            quality.setText(label);
            quality.setVisibility(View.VISIBLE);
            Log.i("ZJdeskRemote", String.format(Locale.ROOT,
                    "video %dx%d render=%.2f decode=%.2f received=%d lost=%d",
                    width, height, outputFps, decodedFps, received, lost));
        }
        lastReport = now;
    }

    private boolean position(float x, float y, boolean clamp) {
        if (videoBounds.isEmpty() || (!clamp && !videoBounds.contains(x, y))) return false;
        lastX = Math.max(0, Math.min(1, (x - videoBounds.left) / videoBounds.width()));
        lastY = Math.max(0, Math.min(1, (y - videoBounds.top) / videoBounds.height()));
        return true;
    }

    private boolean pointer(MotionEvent event) {
        if (!controlling || videoBounds.isEmpty()) return false;
        float x = event.getX();
        float y = event.getY();
        switch (event.getActionMasked()) {
            case MotionEvent.ACTION_DOWN:
                gesture = Gesture.TAP;
                downX = x;
                downY = y;
                if (event.isFromSource(InputDevice.SOURCE_MOUSE) && position(x, y, false)) {
                    gesture = Gesture.DRAG;
                    pressPointer(event.getButtonState());
                }
                break;
            case MotionEvent.ACTION_POINTER_DOWN:
                releasePointer();
                if (!controlling) return true;
                if (event.getPointerCount() == 2 && gesture != Gesture.IGNORE) {
                    gesture = Gesture.TWO_FINGERS;
                    span = fingerSpan(event);
                    midpointX = (x + event.getX(1)) / 2;
                    midpointY = (y + event.getY(1)) / 2;
                    wheelDistance = 0;
                } else {
                    gesture = Gesture.IGNORE;
                }
                break;
            case MotionEvent.ACTION_MOVE:
                if (event.getPointerCount() == 2 && gesture != Gesture.IGNORE) {
                    moveTwoFingers(event);
                    break;
                }
                if (gesture == Gesture.TAP && Math.hypot(x - downX, y - downY) > touchSlop) {
                    if (!position(downX, downY, false)) {
                        gesture = Gesture.IGNORE;
                        break;
                    }
                    gesture = Gesture.DRAG;
                    pressPointer(event.getButtonState());
                }
                long now = SystemClock.uptimeMillis();
                if (pressed && now - lastMove >= 8 && position(x, y, true)) {
                    sendPointer("move", 0, false);
                    lastMove = now;
                }
                break;
            case MotionEvent.ACTION_POINTER_UP:
                gesture = Gesture.IGNORE;
                break;
            case MotionEvent.ACTION_UP:
                if (gesture == Gesture.TAP && videoBounds.contains(downX, downY)
                        && position(x, y, false)) pressPointer(event.getButtonState());
                if (pressed) position(x, y, true);
                releasePointer();
                gesture = Gesture.NONE;
                break;
            case MotionEvent.ACTION_CANCEL:
                releasePointer();
                gesture = Gesture.NONE;
                break;
            default:
                break;
        }
        return true;
    }

    private float fingerSpan(MotionEvent event) {
        return (float) Math.hypot(event.getX(1) - event.getX(), event.getY(1) - event.getY());
    }

    private void moveTwoFingers(MotionEvent event) {
        float distance = fingerSpan(event);
        float x = (event.getX() + event.getX(1)) / 2;
        float y = (event.getY() + event.getY(1)) / 2;
        float spanDelta = Math.abs(distance - span);
        float dx = Math.abs(x - midpointX);
        float dy = Math.abs(y - midpointY);
        if (gesture == Gesture.TWO_FINGERS) {
            if (spanDelta > Math.max(touchSlop, Math.max(dx, dy))) gesture = Gesture.ZOOM;
            else if (dy > Math.max(touchSlop, dx)) gesture = Gesture.SCROLL;
            else if (zoom > 1 && dx > Math.max(touchSlop, dy)) gesture = Gesture.PAN;
            else return;
        }
        if (gesture == Gesture.ZOOM && span > 0) {
            float nextZoom = Math.max(1, Math.min(MAX_ZOOM, zoom * distance / span));
            float factor = nextZoom / zoom;
            float centerX = video.getWidth() / 2f;
            float centerY = video.getHeight() / 2f;
            offsetX = x - centerX + (centerX + offsetX - midpointX) * factor;
            offsetY = y - centerY + (centerY + offsetY - midpointY) * factor;
            zoom = nextZoom;
            layoutVideo();
        } else if (gesture == Gesture.SCROLL) {
            wheelDistance += midpointY - y;
            int steps = Math.max(-10, Math.min(10, (int) (wheelDistance / dp(24))));
            if (steps != 0 && position(x, y, true)) {
                wheelDistance -= steps * dp(24);
                scroll(steps);
            }
        } else if (gesture == Gesture.PAN) {
            offsetX += x - midpointX;
            offsetY += y - midpointY;
            layoutVideo();
        }
        span = distance;
        midpointX = x;
        midpointY = y;
    }

    private void pressPointer(int buttons) {
        pressedButton = rightClick || (buttons & MotionEvent.BUTTON_SECONDARY) != 0 ? 2
                : (buttons & MotionEvent.BUTTON_TERTIARY) != 0 ? 4 : 1;
        rightClick = false;
        updateRightButton();
        pressed = true;
        lastMove = 0;
        sendPointer("button", pressedButton, true);
    }

    private void sendPointer(String kind, int button, boolean down) {
        session.input(RemoteSession.json("kind", kind, "x", lastX, "y", lastY,
                "button", button, "pressed", down));
    }

    private void releasePointer() {
        if (!pressed) return;
        pressed = false;
        sendPointer("button", pressedButton, false);
    }

    private void scroll(int steps) {
        if (steps == 0) return;
        session.input(RemoteSession.json("kind", "wheel", "x", lastX, "y", lastY,
                "steps", Math.max(-10, Math.min(10, steps))));
    }

    private void showKeys() {
        if (!controlling || keyboardDialog != null) return;
        closeRemoteKeyboard();
        String[] labels = {"Esc", "Tab", "Enter", "Backspace", "Delete", "←", "↑", "→", "↓", "Ctrl+C", "Ctrl+V"};
        int[] keys = {0, 1, 4, 3, 7, 18, 19, 20, 21};
        keyboardDialog = new AlertDialog.Builder(this).setTitle("功能键").setItems(labels, (dialog, index) -> {
            if (index < keys.length) {
                int key = QT_SPECIAL + keys[index];
                sendKey(key, true);
                sendKey(key, false);
            } else {
                int key = index == keys.length ? 'C' : 'V';
                sendKey(QT_SPECIAL + 0x21, true);
                sendKey(key, true);
                sendKey(key, false);
                sendKey(QT_SPECIAL + 0x21, false);
            }
        }).create();
        showKeyboardDialog(keyboardDialog);
    }

    private void showTextInput() {
        if (!controlling || keyboardDialog != null) return;
        releasePointer();
        for (int key : new HashSet<>(pressedKeys)) sendKey(key, false);
        boolean opening = !remoteKeyboard.hasFocus();
        remoteKeyboard.setVisibility(View.VISIBLE);
        remoteKeyboard.requestFocus();
        remoteKeyboard.post(() -> {
            if (!controlling || !remoteKeyboard.hasFocus()) return;
            InputMethodManager ime = getSystemService(InputMethodManager.class);
            if (opening) ime.restartInput(remoteKeyboard);
            ime.showSoftInput(remoteKeyboard, InputMethodManager.SHOW_IMPLICIT);
        });
    }

    private void closeRemoteKeyboard() {
        if (remoteKeyboard.getVisibility() != View.VISIBLE) return;
        remoteImeVisible = false;
        remoteKeyboard.setVisibility(View.INVISIBLE);
        operationPage.setPadding(0, 0, 0, 0);
        getSystemService(InputMethodManager.class).hideSoftInputFromWindow(remoteKeyboard.getWindowToken(), 0);
    }

    private void sendText(String text) {
        if (!controlling || !text.chars().allMatch(c -> c >= 32 && c <= 126)) return;
        KeyEvent[] events = KeyCharacterMap.load(KeyCharacterMap.VIRTUAL_KEYBOARD).getEvents(text.toCharArray());
        if (events == null) return;
        for (KeyEvent event : events) sendKey(qtKey(event), event.getAction() == KeyEvent.ACTION_DOWN);
    }

    private void tapAndroidKey(int code) {
        int key = qtKey(new KeyEvent(KeyEvent.ACTION_DOWN, code));
        sendKey(key, true);
        sendKey(key, false);
    }

    private void showKeyboardDialog(AlertDialog dialog) {
        keyboardDialog = dialog;
        dialog.setOnDismissListener(ignored -> {
            if (keyboardDialog == dialog) keyboardDialog = null;
        });
        dialog.show();
    }

    private void sendKey(int key, boolean down) {
        if (!controlling || key == 0) return;
        if (down) pressedKeys.add(key);
        else pressedKeys.remove(key);
        session.input(RemoteSession.json("kind", "key", "key", key, "pressed", down));
    }

    @Override public boolean dispatchKeyEvent(KeyEvent event) {
        if (controlling && event.getKeyCode() != KeyEvent.KEYCODE_BACK) {
            int key = qtKey(event);
            if (key != 0) {
                sendKey(key, event.getAction() == KeyEvent.ACTION_DOWN);
                return true;
            }
        }
        return super.dispatchKeyEvent(event);
    }

    private int qtKey(KeyEvent event) {
        int key = event.getKeyCode();
        if (key >= KeyEvent.KEYCODE_A && key <= KeyEvent.KEYCODE_Z) return 'A' + key - KeyEvent.KEYCODE_A;
        if (key >= KeyEvent.KEYCODE_0 && key <= KeyEvent.KEYCODE_9) return '0' + key - KeyEvent.KEYCODE_0;
        if (key >= KeyEvent.KEYCODE_F1 && key <= KeyEvent.KEYCODE_F12)
            return QT_SPECIAL + 0x30 + key - KeyEvent.KEYCODE_F1;
        return switch (key) {
            case KeyEvent.KEYCODE_ESCAPE -> QT_SPECIAL;
            case KeyEvent.KEYCODE_TAB -> QT_SPECIAL + 1;
            case KeyEvent.KEYCODE_DEL -> QT_SPECIAL + 3;
            case KeyEvent.KEYCODE_ENTER -> QT_SPECIAL + 4;
            case KeyEvent.KEYCODE_INSERT -> QT_SPECIAL + 6;
            case KeyEvent.KEYCODE_FORWARD_DEL -> QT_SPECIAL + 7;
            case KeyEvent.KEYCODE_MOVE_HOME -> QT_SPECIAL + 16;
            case KeyEvent.KEYCODE_MOVE_END -> QT_SPECIAL + 17;
            case KeyEvent.KEYCODE_DPAD_LEFT -> QT_SPECIAL + 18;
            case KeyEvent.KEYCODE_DPAD_UP -> QT_SPECIAL + 19;
            case KeyEvent.KEYCODE_DPAD_RIGHT -> QT_SPECIAL + 20;
            case KeyEvent.KEYCODE_DPAD_DOWN -> QT_SPECIAL + 21;
            case KeyEvent.KEYCODE_PAGE_UP -> QT_SPECIAL + 22;
            case KeyEvent.KEYCODE_PAGE_DOWN -> QT_SPECIAL + 23;
            case KeyEvent.KEYCODE_SHIFT_LEFT, KeyEvent.KEYCODE_SHIFT_RIGHT -> QT_SPECIAL + 0x20;
            case KeyEvent.KEYCODE_CTRL_LEFT, KeyEvent.KEYCODE_CTRL_RIGHT -> QT_SPECIAL + 0x21;
            case KeyEvent.KEYCODE_META_LEFT, KeyEvent.KEYCODE_META_RIGHT -> QT_SPECIAL + 0x22;
            case KeyEvent.KEYCODE_ALT_LEFT, KeyEvent.KEYCODE_ALT_RIGHT -> QT_SPECIAL + 0x23;
            default -> {
                int plain = event.getUnicodeChar(0);
                yield plain >= 32 && plain <= 126 ? plain : 0;
            }
        };
    }

    @Override protected void onPause() {
        closeRemoteKeyboard();
        releasePointer();
        for (int key : new HashSet<>(pressedKeys)) sendKey(key, false);
        super.onPause();
    }

    @Override protected void onStop() {
        if (connected) session.disconnect();
        super.onStop();
    }

    @Override protected void onDestroy() {
        session.dispose();
        renderer.release();
        factory.dispose();
        egl.release();
        super.onDestroy();
    }
}
