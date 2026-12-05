package org.opentony.app;

import android.os.Bundle;
import android.view.ViewGroup;

import org.libsdl.app.SDLActivity;

public class GameActivity extends SDLActivity {
    private PadOverlay overlay;

    @Override
    protected String[] getLibraries() {
        return new String[] { "SDL3", "main" };
    }

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        if (mLayout != null) {   // null when SDL could not load its libraries
            overlay = new PadOverlay(this);
            mLayout.addView(overlay, new ViewGroup.LayoutParams(-1, -1));
        }
    }

    @Override
    protected void onDestroy() {
        if (overlay != null) overlay.close();
        super.onDestroy();
        System.exit(0);
    }
}
