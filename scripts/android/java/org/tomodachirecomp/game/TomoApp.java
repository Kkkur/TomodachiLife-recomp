package org.tomodachirecomp.game;

import android.app.Application;
import android.util.Log;

// Reserves the game's fixed address ranges before SDL loads the big libraries (va_reserve.c)
public class TomoApp extends Application {
    static {
        try {
            System.loadLibrary("tomo_va");
        } catch (UnsatisfiedLinkError e) {
            Log.e("tomo_va", "libtomo_va.so did not load", e);
        }
    }
}
