package org.quakec.engine;

import org.libsdl.app.SDLActivity;

/** The game itself: SDL loads libmain.so and calls its main with these arguments. */
public class GameActivity extends SDLActivity {
    @Override
    protected String[] getArguments() {
        return new String[] { "-basedir", getExternalFilesDir(null).getAbsolutePath() };
    }
}
