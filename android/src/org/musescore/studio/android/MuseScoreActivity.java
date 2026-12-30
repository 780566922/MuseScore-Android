package org.musescore.studio.android;

import android.content.Intent;
import org.qtproject.qt.android.bindings.QtActivity;

import java.util.ArrayList;
import java.util.Arrays;

/**
 * Qt's Android file dialog maps the *.xml name filter to the desktop MIME type
 * "application/xml", while Android's document provider reports .xml files as
 * "text/xml". The ColorOS picker then hides every .xml file from the "open
 * score" dialog. Add the Android XML MIME types to the intent before it is
 * launched so MusicXML files stay selectable.
 */
public class MuseScoreActivity extends QtActivity {
    private static final int QT_FILE_DIALOG_REQUEST_CODE = 1305;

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
