package org.musescore.studio.android;

import android.app.Activity;
import android.content.Intent;
import android.content.pm.ActivityInfo;
import android.content.res.Configuration;
import android.os.Bundle;
import android.system.Os;
import android.util.DisplayMetrics;
import android.util.Log;

import org.qtproject.qt.android.bindings.QtActivity;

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
 */
public class MuseScoreActivity extends QtActivity {
    private static final int QT_FILE_DIALOG_REQUEST_CODE = 1305;
    private static final float PHONE_MAX_SMALLEST_WIDTH_DP = 600f;
    // Logical height (dp) the phone layout should have after downscaling.
    private static final float PHONE_TARGET_HEIGHT_DP = 720f;

    @Override
    public void onCreate(Bundle savedInstanceState) {
        DisplayMetrics dm = getResources().getDisplayMetrics();
        float density = dm.density > 0f ? dm.density : 1f;
        float smallestWidthDp = Math.min(dm.widthPixels, dm.heightPixels) / density;
        if (smallestWidthDp < PHONE_MAX_SMALLEST_WIDTH_DP) {
            float scale = Math.max(0.5f, Math.min(1f, smallestWidthDp / PHONE_TARGET_HEIGHT_DP));
            try {
                Os.setenv("QT_SCALE_FACTOR", String.format(Locale.US, "%.4f", scale), true);
                Log.i("MuseScore", "Phone UI scale=" + scale + " (smallestWidthDp=" + smallestWidthDp + ")");
            } catch (Throwable t) {
                Log.w("MuseScore", "Unable to set QT_SCALE_FACTOR", t);
            }
            setRequestedOrientation(ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE);
        }
        super.onCreate(savedInstanceState);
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
                intent.putExtra(Intent.EXTRA_MIME_TYPES, list.toArray(new String[0]));
            }
        }
        super.startActivityForResult(intent, requestCode);
    }
}
