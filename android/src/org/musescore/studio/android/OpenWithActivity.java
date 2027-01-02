package org.musescore.studio.android;

import android.app.Activity;
import android.content.Intent;
import android.os.Bundle;
import android.util.Log;

/**
 * Lightweight trampoline for external VIEW/SEND intents (Files "Open with",
 * share sheet, WeChat/QQ, OPPO share, etc.).
 *
 * Some file managers launch the target without FLAG_ACTIVITY_NEW_TASK and with
 * FLAG_ACTIVITY_CLEAR_TASK. Delivering that intent straight to the Qt activity
 * either creates a second Qt activity instance in the caller's task or makes
 * Android clear and restart the existing task, which kills the running app and
 * loses the current project. Handling the intent here and forwarding to the
 * main activity with clean flags keeps a single Qt instance alive.
 */
public class OpenWithActivity extends Activity {
    private static final String TAG = "MuseScore";

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        Intent source = getIntent();
        try {
            MuseScoreActivity.queueExternalOpenIntent(source, "OpenWith");
            Intent launch = new Intent(this, MuseScoreActivity.class);
            launch.setAction(Intent.ACTION_MAIN);
            launch.addCategory(Intent.CATEGORY_LAUNCHER);
            launch.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK
                    | Intent.FLAG_ACTIVITY_SINGLE_TOP
                    | Intent.FLAG_ACTIVITY_CLEAR_TOP);
            startActivity(launch);
        } catch (Throwable t) {
            Log.w(TAG, "Unable to forward external open intent", t);
        } finally {
            finish();
        }
    }
}
