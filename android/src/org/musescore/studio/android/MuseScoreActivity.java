package org.musescore.studio.android;

import android.Manifest;
import android.app.ActivityManager;
import android.content.ClipData;
import android.content.ClipDescription;
import android.content.Intent;
import android.content.pm.ActivityInfo;
import android.content.pm.PackageManager;
import android.content.res.Configuration;
import android.graphics.Rect;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Environment;
import android.provider.Settings;
import android.system.Os;
import android.util.DisplayMetrics;
import android.util.Log;
import android.view.Display;
import android.view.DragAndDropPermissions;
import android.view.DragEvent;
import android.view.InputDevice;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowInsets;
import android.view.WindowManager;
import android.view.WindowMetrics;

import org.qtproject.qt.android.bindings.QtActivity;

import java.io.File;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Locale;

/**
 * Qt's Android file dialog maps the *.xml name filter to the desktop MIME type
 * "application/xml", while Android's document provider reports .xml files as
 * "text/xml". The ColorOS picker then hides every .xml file from the "open
 * score" dialog. Add the Android XML MIME types to the intent before it is
 * launched so MusicXML files stay selectable.
 *
 * Phones (smallest width < 600dp) additionally get a downscaled Qt UI and
 * landscape orientation so the desktop layout fits completely; tablets are
 * left untouched.
 *
 * Files opened from other apps (VIEW/SEND intents), OPPO's temporary storage
 * (drag and drop) and the file manager are queued as URI strings here and
 * consumed by ApplicationActionController in C++.
 */
public class MuseScoreActivity extends QtActivity {
    private static final String TAG = "MuseScore";
    private static final int QT_FILE_DIALOG_REQUEST_CODE = 1305;
    private static final int LEGACY_STORAGE_REQUEST_CODE = 1306;
    private static final float PHONE_MAX_SMALLEST_WIDTH_DP = 600f;
    // Logical height (dp) the phone layout should have after downscaling.
    private static final float PHONE_TARGET_HEIGHT_DP = 720f;
    private static final int MAX_INTENT_DEPTH = 4;

    private static final ArrayList<String> sPendingOpenUris = new ArrayList<>();
    private static volatile boolean sLowPerformanceMode = false;
    private static volatile float sAppliedUiScale = 1f;
    private static volatile int[] sSafeAreaInsets = new int[] { 0, 0, 0, 0 };
    private DragAndDropPermissions sDragAndDropPermissions;
    private boolean mPhoneMode;

    /**
     * Whether this device is weak enough that the high-refresh / high-frame-rate
     * profile would do more harm than good. Checked once per activity creation so
     * both the Java display-mode request and the Qt-side animation timers use the
     * same profile.
     */
    public static boolean isLowPerformanceMode() {
        return sLowPerformanceMode;
    }

    private void initPerformanceProfile() {
        boolean lowRam = false;
        int memoryClassMb = 0;
        long totalRamMb = 0;
        try {
            ActivityManager am = (ActivityManager) getSystemService(ACTIVITY_SERVICE);
            if (am != null) {
                lowRam = am.isLowRamDevice();
                memoryClassMb = am.getMemoryClass();
                ActivityManager.MemoryInfo info = new ActivityManager.MemoryInfo();
                am.getMemoryInfo(info);
                totalRamMb = info.totalMem / (1024L * 1024L);
            }
        } catch (Throwable t) {
            Log.w(TAG, "Unable to read device memory info", t);
        }
        final int cores = Runtime.getRuntime().availableProcessors();
        // 4 GB / 4 cores is the practical boundary below which full-frame
        // notation repaints and a 120 fps playhead timer would stutter.
        final boolean low = lowRam || memoryClassMb < 256 || cores <= 4 || totalRamMb <= 4096L;
        sLowPerformanceMode = low;
        Log.i(TAG, "Device performance profile: " + (low ? "low" : "high")
                    + " (cores=" + cores + ", ramMb=" + totalRamMb
                    + ", memoryClassMb=" + memoryClassMb + ", lowRam=" + lowRam + ")");
    }

    @Override
    public void onCreate(Bundle savedInstanceState) {
        initPerformanceProfile();
        final int smallestWidthDp = currentSmallestWidthDp();
        mPhoneMode = smallestWidthDp > 0 && smallestWidthDp < PHONE_MAX_SMALLEST_WIDTH_DP;
        if (mPhoneMode) {
            float scale = Math.max(0.5f, Math.min(1f, smallestWidthDp / PHONE_TARGET_HEIGHT_DP));
            sAppliedUiScale = scale;
            try {
                Os.setenv("QT_SCALE_FACTOR", String.format(Locale.US, "%.4f", scale), true);
                Log.i(TAG, "Phone UI scale=" + scale + " (smallestWidthDp=" + smallestWidthDp + ")");
            } catch (Throwable t) {
                Log.w(TAG, "Unable to set QT_SCALE_FACTOR", t);
            }
            setRequestedOrientation(ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE);
        } else {
            sAppliedUiScale = 1f;
        }

        Log.i(TAG, "onCreate capturing initial intent: " + describeIntent(getIntent()));
        captureOpenIntent(getIntent(), "onCreate");

        // Qt 6.10.2 aborts when an Android accessibility service queries the Qt
        // view while the render thread creates/restores its EGL surface:
        // "Failed to acquire deadlock protector for QAndroidPlatformOpenGLWindow::eglSurface()".
        // Disable Qt's Android accessibility bridge before QtActivity starts.
        try {
            Os.setenv("QT_ANDROID_DISABLE_ACCESSIBILITY", "1", true);
        } catch (Throwable t) {
            Log.w(TAG, "Unable to set QT_ANDROID_DISABLE_ACCESSIBILITY", t);
        }

        super.onCreate(savedInstanceState);
        applyPreferredDisplayMode(!sLowPerformanceMode);
        startOnDragListener();
        installSafeAreaInsetsListener();
        requestLegacyStoragePermissionsIfNeeded();
    }

    /**
     * Window size of the current task/display in dp. Android 15+ no longer
     * removes system bars from Configuration, and on foldables the window can
     * move between the cover and inner screens; prefer WindowMetrics when it
     * is available.
     */
    private int currentSmallestWidthDp() {
        DisplayMetrics dm = getResources().getDisplayMetrics();
        float density = dm.density > 0f ? dm.density : 1f;
        int widthPx = dm.widthPixels;
        int heightPx = dm.heightPixels;
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            try {
                WindowMetrics metrics = getWindowManager().getCurrentWindowMetrics();
                Rect bounds = metrics.getBounds();
                if (bounds.width() > 0 && bounds.height() > 0) {
                    widthPx = bounds.width();
                    heightPx = bounds.height();
                }
            } catch (Throwable t) {
                Log.w(TAG, "Unable to read WindowMetrics, using display metrics", t);
            }
        }
        return Math.round(Math.min(widthPx, heightPx) / density);
    }

    @Override
    public void onConfigurationChanged(Configuration newConfig) {
        super.onConfigurationChanged(newConfig);
        // A foldable can switch from its cover (phone) screen to the inner
        // tablet screen without recreating the activity (configChanges covers
        // screenSize/smallestScreenSize). Release the phone orientation lock
        // on large screens and restore it when folding back to a phone.
        final int smallestWidthDp = newConfig.smallestScreenWidthDp > 0
                                    ? newConfig.smallestScreenWidthDp
                                    : currentSmallestWidthDp();
        final boolean phone = smallestWidthDp > 0 && smallestWidthDp < PHONE_MAX_SMALLEST_WIDTH_DP;
        if (phone != mPhoneMode) {
            mPhoneMode = phone;
            if (phone) {
                setRequestedOrientation(ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE);
            } else {
                setRequestedOrientation(ActivityInfo.SCREEN_ORIENTATION_UNSPECIFIED);
            }
            Log.i(TAG, "Window class changed: phone=" + phone + " (smallestWidthDp=" + smallestWidthDp + ")");
        }
        refreshSafeAreaInsets();
    }

    @Override
    public void onResume() {
        super.onResume();
        applyPreferredDisplayMode(!sLowPerformanceMode);
        refreshSafeAreaInsets();
    }

    /**
     * Ask the system for the highest refresh rate supported at the current
     * resolution while MuseScore is in the foreground. By default adaptive
     * refresh-rate policies keep third-party apps at 60 Hz, which makes
     * scrolling the score and the waveform feel much less responsive than the
     * tablet's 120/144 Hz panel can deliver. The preference is cleared while
     * the activity is in the background so other apps are unaffected.
     */
    private void applyPreferredDisplayMode(boolean highRefreshRate) {
        try {
            final WindowManager.LayoutParams lp = getWindow().getAttributes();
            if (!highRefreshRate) {
                lp.preferredDisplayModeId = 0;
                lp.preferredRefreshRate = 0f;
                getWindow().setAttributes(lp);
                return;
            }

            Display display = Build.VERSION.SDK_INT >= Build.VERSION_CODES.R
                              ? getDisplay()
                              : getWindowManager().getDefaultDisplay();
            if (display == null) {
                return;
            }
            final Display.Mode current = display.getMode();
            Display.Mode best = null;
            for (Display.Mode mode : display.getSupportedModes()) {
                if (mode.getPhysicalWidth() != current.getPhysicalWidth()
                    || mode.getPhysicalHeight() != current.getPhysicalHeight()) {
                    continue;
                }
                if (best == null || mode.getRefreshRate() > best.getRefreshRate()) {
                    best = mode;
                }
            }
            if (best == null || best.getModeId() == lp.preferredDisplayModeId) {
                return;
            }
            lp.preferredDisplayModeId = best.getModeId();
            lp.preferredRefreshRate = best.getRefreshRate();
            getWindow().setAttributes(lp);
            Log.i(TAG, "Requested display mode " + best.getModeId()
                        + " at " + best.getRefreshRate() + " Hz");
        } catch (Throwable t) {
            Log.w(TAG, "Unable to request high refresh rate", t);
        }
    }

    @Override
    public void onPause() {
        applyPreferredDisplayMode(false);
        super.onPause();
    }

    /** Called from C++ to recover from a stale base UI scale (e.g. unfolded foldable). */
    public float getAppliedUiScale() {
        return sAppliedUiScale;
    }

    /**
     * Whether a real hardware keyboard is attached. Touch screens, power keys
     * and Android's virtual keyboard device also advertise SOURCE_KEYBOARD, so
     * only a non-virtual device that reports an alphabetic keyboard counts.
     */
    public boolean hasHardwareKeyboard() {
        try {
            android.hardware.input.InputManager inputManager =
                (android.hardware.input.InputManager) getSystemService(INPUT_SERVICE);
            if (inputManager != null) {
                int[] ids = inputManager.getInputDeviceIds();
                for (int id : ids) {
                    InputDevice device = inputManager.getInputDevice(id);
                    if (device == null || device.isVirtual()) {
                        continue;
                    }
                    if ((device.getSources() & InputDevice.SOURCE_KEYBOARD) == InputDevice.SOURCE_KEYBOARD
                        && device.getKeyboardType() == InputDevice.KEYBOARD_TYPE_ALPHABETIC) {
                        return true;
                    }
                }
            }
            Configuration config = getResources().getConfiguration();
            return config.hardKeyboardHidden == Configuration.HARDKEYBOARDHIDDEN_NO
                   && config.keyboard != Configuration.KEYBOARD_NOKEYS;
        } catch (Throwable t) {
            Log.w(TAG, "Unable to query hardware keyboard", t);
            return false;
        }
    }

    /** Called from C++ on the Qt thread. Inset values are physical pixels. */
    public int[] getSafeAreaInsets() {
        return sSafeAreaInsets.clone();
    }

    /**
     * Android 11+ uses the special "all files access" permission. Android
     * 8-10 has no such permission page; legacy shared storage is controlled by
     * the normal READ/WRITE_EXTERNAL_STORAGE runtime permissions instead.
     */
    public boolean isStorageAccessGranted() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            return Environment.isExternalStorageManager();
        }
        return checkSelfPermission(Manifest.permission.READ_EXTERNAL_STORAGE) == PackageManager.PERMISSION_GRANTED
               && checkSelfPermission(Manifest.permission.WRITE_EXTERNAL_STORAGE) == PackageManager.PERMISSION_GRANTED;
    }

    private void requestLegacyStoragePermissionsIfNeeded() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            return;
        }
        if (!isStorageAccessGranted()) {
            Log.i(TAG, "Requesting legacy storage permissions");
            requestPermissions(new String[] {
                Manifest.permission.READ_EXTERNAL_STORAGE,
                Manifest.permission.WRITE_EXTERNAL_STORAGE
            }, LEGACY_STORAGE_REQUEST_CODE);
        }
    }

    @Override
    public void onRequestPermissionsResult(int requestCode, String[] permissions, int[] grantResults) {
        super.onRequestPermissionsResult(requestCode, permissions, grantResults);
        if (requestCode == LEGACY_STORAGE_REQUEST_CODE) {
            Log.i(TAG, "Legacy storage permission result: granted=" + isStorageAccessGranted());
        }
    }

    private void installSafeAreaInsetsListener() {
        final View decor = getWindow().getDecorView();
        decor.setOnApplyWindowInsetsListener(new View.OnApplyWindowInsetsListener() {
            @Override
            public WindowInsets onApplyWindowInsets(View v, WindowInsets insets) {
                int left = 0;
                int top = 0;
                int right = 0;
                int bottom = 0;
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
                    android.graphics.Insets bars = insets.getInsets(WindowInsets.Type.systemBars());
                    android.graphics.Insets cutout = insets.getInsets(WindowInsets.Type.displayCutout());
                    left = Math.max(bars.left, cutout.left);
                    top = Math.max(bars.top, cutout.top);
                    right = Math.max(bars.right, cutout.right);
                    bottom = Math.max(bars.bottom, cutout.bottom);
                } else {
                    left = insets.getSystemWindowInsetLeft();
                    top = insets.getSystemWindowInsetTop();
                    right = insets.getSystemWindowInsetRight();
                    bottom = insets.getSystemWindowInsetBottom();
                    if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
                        android.view.DisplayCutout cutout = insets.getDisplayCutout();
                        if (cutout != null) {
                            left = Math.max(left, cutout.getSafeInsetLeft());
                            top = Math.max(top, cutout.getSafeInsetTop());
                            right = Math.max(right, cutout.getSafeInsetRight());
                            bottom = Math.max(bottom, cutout.getSafeInsetBottom());
                        }
                    }
                }
                int[] next = new int[] { left, top, right, bottom };
                if (!java.util.Arrays.equals(next, sSafeAreaInsets)) {
                    sSafeAreaInsets = next;
                    Log.i(TAG, "Safe area insets changed: " + left + "," + top + "," + right + "," + bottom);
                }
                return insets;
            }
        });
        decor.requestApplyInsets();
    }

    private void refreshSafeAreaInsets() {
        try {
            View decor = getWindow().getDecorView();
            decor.requestApplyInsets();
            decor.post(new Runnable() {
                @Override
                public void run() {
                    try {
                        getWindow().getDecorView().requestApplyInsets();
                    } catch (Throwable ignored) {
                    }
                }
            });
        } catch (Throwable ignored) {
        }
    }

    @Override
    public void onNewIntent(Intent intent) {
        super.onNewIntent(intent);
        setIntent(intent);
        Log.i(TAG, "onNewIntent capturing intent: " + describeIntent(intent));
        captureOpenIntent(intent, "onNewIntent");
    }

    /** Called from C++ through JNI to open the storage access permission page. */
    public void openAllFilesAccessSettings() {
        runOnUiThread(new Runnable() {
            @Override
            public void run() {
                if (Build.VERSION.SDK_INT < Build.VERSION_CODES.R) {
                    // Android 8-10: no "all files access" page; use the normal
                    // runtime permission dialog (or the app details page if
                    // the permission was permanently denied).
                    requestPermissions(new String[] {
                        Manifest.permission.READ_EXTERNAL_STORAGE,
                        Manifest.permission.WRITE_EXTERNAL_STORAGE
                    }, LEGACY_STORAGE_REQUEST_CODE);
                    return;
                }
                final String packageName = getPackageName();
                final String[] actions = new String[] {
                    Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION,
                    Settings.ACTION_APPLICATION_DETAILS_SETTINGS,
                    Settings.ACTION_MANAGE_ALL_FILES_ACCESS_PERMISSION
                };
                for (String action : actions) {
                    try {
                        Intent intent = new Intent(action);
                        if (Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION.equals(action)
                                || Settings.ACTION_APPLICATION_DETAILS_SETTINGS.equals(action)) {
                            intent.setData(Uri.parse("package:" + packageName));
                        }
                        intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
                        if (intent.resolveActivity(getPackageManager()) == null) {
                            Log.i(TAG, "Settings action unavailable, trying next: " + action);
                            continue;
                        }
                        Log.i(TAG, "Requesting all-files access via " + action
                                + " data=" + intent.getDataString() + " package=" + packageName);
                        startActivity(intent);
                        Log.i(TAG, "All-files access settings requested via " + action);
                        return;
                    } catch (Throwable t) {
                        Log.w(TAG, "Unable to open settings via " + action, t);
                    }
                }
                Log.e(TAG, "Could not open all-files access settings");
            }
        });
    }

    @Override
    protected void onDestroy() {
        releaseDragPermissions();
        super.onDestroy();
    }

    /** Called from C++ through JNI on the Qt thread. */
    public static synchronized String[] consumePendingOpenUris() {
        if (sPendingOpenUris.isEmpty()) {
            return new String[0];
        }
        String[] result = sPendingOpenUris.toArray(new String[0]);
        sPendingOpenUris.clear();
        return result;
    }

    private static synchronized void enqueueUri(String value, String source) {
        String uri = normalizeOpenTarget(value);
        if (uri == null) {
            return;
        }
        if (sPendingOpenUris.contains(uri)) {
            Log.i(TAG, "Open target already queued, skip: " + uri);
            return;
        }
        sPendingOpenUris.add(uri);
        Log.i(TAG, "Queued open target from " + source + ": " + uri);
    }

    private static String normalizeOpenTarget(String value) {
        if (value == null) {
            return null;
        }
        String text = value.trim();
        while (text.length() >= 2 && (text.charAt(0) == '"' || text.charAt(0) == '\'')
                && text.charAt(text.length() - 1) == text.charAt(0)) {
            text = text.substring(1, text.length() - 1).trim();
        }
        if (text.isEmpty()) {
            return null;
        }
        if (text.startsWith("content://") || text.startsWith("file://")) {
            return text;
        }
        if (text.startsWith("/")) {
            try {
                return Uri.fromFile(new File(text)).toString();
            } catch (Throwable t) {
                Log.w(TAG, "Invalid file path: " + text, t);
            }
        }
        return null;
    }

    private static void enqueueFromText(String text, String source) {
        if (text == null) {
            return;
        }
        String trimmed = text.trim();
        if (trimmed.isEmpty()) {
            return;
        }
        if (normalizeOpenTarget(trimmed) != null) {
            enqueueUri(trimmed, source);
            return;
        }
        // Some drag sources put a label plus the path/URI in one text item.
        String[] parts = trimmed.split("[\\s\\r\\n]+");
        for (String part : parts) {
            if (normalizeOpenTarget(part) != null) {
                enqueueUri(part, source);
            }
        }
    }

    private static void enqueueClipData(ClipData clip, String source, int depth) {
        if (clip == null || depth > MAX_INTENT_DEPTH) {
            return;
        }
        for (int i = 0; i < clip.getItemCount(); ++i) {
            enqueueClipItem(clip.getItemAt(i), source, depth);
        }
    }

    private static void enqueueClipItem(ClipData.Item item, String source, int depth) {
        if (item == null || depth > MAX_INTENT_DEPTH) {
            return;
        }
        Uri uri = item.getUri();
        if (uri != null) {
            enqueueUri(uri.toString(), source + ":clipUri");
        }
        Intent intent = item.getIntent();
        if (intent != null) {
            enqueueFromIntent(intent, source + ":clipIntent", depth + 1);
        }
        CharSequence text = item.getText();
        if (text != null) {
            enqueueFromText(text.toString(), source + ":clipText");
        }
    }

    private static void enqueueStreamValue(Object value, String source, int depth) {
        if (value == null || depth > MAX_INTENT_DEPTH) {
            return;
        }
        if (value instanceof Uri) {
            enqueueUri(value.toString(), source);
        } else if (value instanceof CharSequence) {
            enqueueFromText(value.toString(), source);
        } else if (value instanceof Intent) {
            enqueueFromIntent((Intent) value, source + ":nestedIntent", depth + 1);
        } else if (value instanceof ClipData) {
            enqueueClipData((ClipData) value, source + ":nestedClip", depth + 1);
        } else if (value instanceof ArrayList<?>) {
            for (Object entry : (ArrayList<?>) value) {
                enqueueStreamValue(entry, source, depth);
            }
        } else if (value instanceof Object[]) {
            for (Object entry : (Object[]) value) {
                enqueueStreamValue(entry, source, depth);
            }
        } else if (value instanceof Bundle) {
            enqueueBundle((Bundle) value, source, depth + 1);
        }
    }

    private static void enqueueBundle(Bundle extras, String source, int depth) {
        if (extras == null || depth > MAX_INTENT_DEPTH) {
            return;
        }
        Object stream = extras.get(Intent.EXTRA_STREAM);
        if (stream != null) {
            enqueueStreamValue(stream, source + ":extraStream", depth);
        }
    }

    private static void enqueueFromIntent(Intent intent, String source, int depth) {
        if (intent == null || depth > MAX_INTENT_DEPTH) {
            return;
        }
        Uri data = intent.getData();
        if (data != null) {
            enqueueUri(data.toString(), source + ":data");
        }
        enqueueClipData(intent.getClipData(), source, depth);
        Bundle extras = intent.getExtras();
        if (extras != null) {
            enqueueBundle(extras, source, depth);
        }
    }

    /**
     * Called by OpenWithActivity, which handles external VIEW/SEND intents
     * instead of letting Android launch a second Qt activity instance.
     */
    public static void queueExternalOpenIntent(Intent intent, String source) {
        Log.i(TAG, "Queue external open intent from " + source + ": " + describeIntent(intent));
        captureOpenIntent(intent, source);
    }

    private static void captureOpenIntent(Intent intent, String source) {
        if (intent == null) {
            return;
        }
        String action = intent.getAction();
        if (!Intent.ACTION_VIEW.equals(action)
                && !Intent.ACTION_SEND.equals(action)
                && !Intent.ACTION_SEND_MULTIPLE.equals(action)) {
            return;
        }
        enqueueFromIntent(intent, source, 0);
    }

    private static String describeIntent(Intent intent) {
        if (intent == null) {
            return "null";
        }
        return "action=" + intent.getAction()
                + " data=" + intent.getDataString()
                + " type=" + intent.getType()
                + " clip=" + describeClip(intent.getClipData())
                + " extras=" + bundleKeys(intent.getExtras());
    }

    private static String bundleKeys(Bundle bundle) {
        if (bundle == null) {
            return "null";
        }
        return bundle.keySet().toString();
    }

    private static String describeClip(ClipData clip) {
        if (clip == null) {
            return "null";
        }
        StringBuilder sb = new StringBuilder();
        sb.append("items=").append(clip.getItemCount());
        for (int i = 0; i < clip.getItemCount(); ++i) {
            ClipData.Item item = clip.getItemAt(i);
            sb.append(" [uri=").append(item.getUri());
            CharSequence text = item.getText();
            sb.append(" text=").append(text == null ? "null" : text.toString());
            Intent intent = item.getIntent();
            sb.append(" intent=").append(intent == null ? "null" : describeIntent(intent));
            sb.append("]");
        }
        return sb.toString();
    }

    private void startOnDragListener() {
        View.OnDragListener listener = new View.OnDragListener() {
            @Override
            public boolean onDrag(View v, DragEvent event) {
                switch (event.getAction()) {
                case DragEvent.ACTION_DRAG_STARTED:
                    Log.i(TAG, "Drag started: desc=" + describeDrag(event.getClipDescription())
                            + " clip=" + describeClip(event.getClipData()));
                    return true;
                case DragEvent.ACTION_DRAG_ENTERED:
                case DragEvent.ACTION_DRAG_LOCATION:
                case DragEvent.ACTION_DRAG_EXITED:
                    return true;
                case DragEvent.ACTION_DROP:
                    releaseDragPermissions();
                    try {
                        sDragAndDropPermissions = requestDragAndDropPermissions(event);
                    } catch (Throwable t) {
                        Log.w(TAG, "Unable to request drag permissions", t);
                    }
                    Log.i(TAG, "Drop received: desc=" + describeDrag(event.getClipDescription())
                            + " clip=" + describeClip(event.getClipData()));
                    enqueueClipData(event.getClipData(), "drop", 0);
                    return true;
                case DragEvent.ACTION_DRAG_ENDED:
                    // Keep the URI permission until the C++ side has copied the
                    // dropped content URI into app-private staging storage.
                    Log.i(TAG, "Drag ended: result=" + event.getResult());
                    return true;
                default:
                    return true;
                }
            }
        };

        // The drag can land on any child in the hierarchy (Qt puts a TextureView
        // inside several wrapper views), so every view must accept drag events.
        attachDragListener(getWindow().getDecorView(), listener);
        getWindow().getDecorView().post(new Runnable() {
            @Override
            public void run() {
                attachDragListener(getWindow().getDecorView(), listener);
            }
        });
    }

    private static void attachDragListener(View view, View.OnDragListener listener) {
        if (view == null) {
            return;
        }
        view.setOnDragListener(listener);
        if (view instanceof ViewGroup) {
            ViewGroup group = (ViewGroup) view;
            for (int i = 0; i < group.getChildCount(); ++i) {
                attachDragListener(group.getChildAt(i), listener);
            }
        }
    }

    private static String describeDrag(ClipDescription desc) {
        if (desc == null) {
            return "null";
        }
        StringBuilder sb = new StringBuilder();
        sb.append("label=").append(desc.getLabel()).append(" mimes=[");
        for (int i = 0; i < desc.getMimeTypeCount(); ++i) {
            if (i > 0) {
                sb.append(',');
            }
            sb.append(desc.getMimeType(i));
        }
        sb.append("]");
        return sb.toString();
    }

    private void releaseDragPermissions() {
        if (sDragAndDropPermissions != null) {
            try {
                sDragAndDropPermissions.release();
            } catch (Throwable t) {
                Log.w(TAG, "Unable to release drag permissions", t);
            }
            sDragAndDropPermissions = null;
        }
    }

    @Override
    public void startActivityForResult(Intent intent, int requestCode) {
        if (requestCode == QT_FILE_DIALOG_REQUEST_CODE && intent != null
                && Intent.ACTION_OPEN_DOCUMENT.equals(intent.getAction())) {
            String[] mimes = intent.getStringArrayExtra(Intent.EXTRA_MIME_TYPES);
            if (mimes != null) {
                ArrayList<String> list = new ArrayList<>(Arrays.asList(mimes));
                if (!list.contains("application/xml")) {
                    list.add("application/xml");
                }
                if (!list.contains("text/xml")) {
                    list.add("text/xml");
                }
                boolean hasAudioFileFilter = false;
                for (String mime : list) {
                    if (mime != null && mime.startsWith("audio/") && !mime.equals("audio/midi") && !mime.equals("audio/x-midi")) {
                        hasAudioFileFilter = true;
                        break;
                    }
                }
                if (hasAudioFileFilter && !list.contains("audio/*")) {
                    list.add("audio/*");
                }
                intent.putExtra(Intent.EXTRA_MIME_TYPES, list.toArray(new String[0]));
            }
        }
        super.startActivityForResult(intent, requestCode);
    }
}
