package com.ast.ouyawind;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.DialogInterface;
import android.graphics.SurfaceTexture;
import android.media.AudioManager;
import android.media.MediaPlayer;
import android.os.Bundle;
import android.os.Environment;
import android.text.InputFilter;
import android.text.InputType;
import android.util.Log;
import android.view.Choreographer;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.Surface;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.WindowManager;
import android.view.inputmethod.EditorInfo;
import android.widget.EditText;

import java.io.UnsupportedEncodingException;
import java.util.Locale;

/**
 * The game's window. The game itself is native (source/), on a thread of its own; this hands it the surface to draw on and
 * the controller, and lends it Android's text entry and movie player.
 */
public class MainActivity extends Activity implements SurfaceHolder.Callback {
    private static final String TAG = "ouyaWind";
    private static MainActivity current;

    static {
        System.loadLibrary("ouyawind");
    }

    private static native void nativeStart(String storage, String language);
    private static native void nativeSurface(Surface surface);
    private static native void nativePause(boolean paused);
    private static native void nativeVsync();
    private static native boolean nativeKey(int code, boolean down);
    private static native void nativeAxes(float lx, float ly, float rx, float ry, float l2, float r2, float hatX, float hatY);

    @Override
    protected void onCreate(Bundle saved) {
        super.onCreate(saved);
        current = this;
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        setVolumeControlStream(AudioManager.STREAM_MUSIC);
        SurfaceView view = new SurfaceView(this);
        view.getHolder().addCallback(this);
        setContentView(view);
        nativeStart(Environment.getExternalStorageDirectory().getPath(), Locale.getDefault().getLanguage());
    }

    @Override
    protected void onResume() {
        super.onResume();
        nativePause(false);
        resumed = true;
        countRefreshes();
        synchronized (MOVIE) {
            if (player != null && moviePaused) {
                player.start();
            }
            moviePaused = false;
        }
    }

    @Override
    protected void onPause() {
        super.onPause();
        nativePause(true);
        resumed = false;
        countRefreshes();
        synchronized (MOVIE) {
            if (player != null && !movieEnded) {
                player.pause();
                moviePaused = true;
            }
        }
    }

    @Override
    protected void onDestroy() {
        super.onDestroy();
        if (current == this) {
            current = null;
        }
    }

    @Override
    public void surfaceCreated(SurfaceHolder holder) {
        nativeSurface(holder.getSurface());
    }

    @Override
    public void surfaceChanged(SurfaceHolder holder, int format, int width, int height) {
    }

    @Override
    public void surfaceDestroyed(SurfaceHolder holder) {
        nativeSurface(null);
    }

    @Override
    public boolean dispatchKeyEvent(KeyEvent event) {
        int action = event.getAction();
        if (action == KeyEvent.ACTION_DOWN || action == KeyEvent.ACTION_UP) {
            boolean down = action == KeyEvent.ACTION_DOWN;
            // (held keys repeat: the game counts for itself)
            if (nativeKey(event.getKeyCode(), down)) {
                return true;
            }
        }
        return super.dispatchKeyEvent(event);
    }

    private static float axis(MotionEvent e, int which, int otherwise) {
        float v = e.getAxisValue(which);
        return v != 0f ? v : e.getAxisValue(otherwise);
    }

    @Override
    public boolean dispatchGenericMotionEvent(MotionEvent e) {
        if ((e.getSource() & InputDevice.SOURCE_CLASS_JOYSTICK) != 0 && e.getAction() == MotionEvent.ACTION_MOVE) {
            nativeAxes(e.getAxisValue(MotionEvent.AXIS_X), e.getAxisValue(MotionEvent.AXIS_Y),
                    e.getAxisValue(MotionEvent.AXIS_Z), e.getAxisValue(MotionEvent.AXIS_RZ),
                    axis(e, MotionEvent.AXIS_LTRIGGER, MotionEvent.AXIS_BRAKE), axis(e, MotionEvent.AXIS_RTRIGGER, MotionEvent.AXIS_GAS),
                    e.getAxisValue(MotionEvent.AXIS_HAT_X), e.getAxisValue(MotionEvent.AXIS_HAT_Y));
            return true;
        }
        return super.dispatchGenericMotionEvent(e);
    }

    // ---- the display's refreshes, for the steady 30 frames a second (source/platform/android/gles.cpp present)

    private static volatile boolean refreshesWanted;
    private boolean resumed;
    private boolean counting;

    private final Choreographer.FrameCallback refresh = new Choreographer.FrameCallback() {
        @Override
        public void doFrame(long nanos) {
            nativeVsync();
            if (counting) {
                Choreographer.getInstance().postFrameCallback(this);
            }
        }
    };

    private void countRefreshes() {
        boolean on = resumed && refreshesWanted;
        if (on == counting) {
            return;
        }
        counting = on;
        Choreographer.getInstance().removeFrameCallback(refresh);
        if (on) {
            Choreographer.getInstance().postFrameCallback(refresh);
        }
    }

    static void wantRefreshes(boolean on) {
        refreshesWanted = on;
        final MainActivity a = current;
        if (a != null) {
            a.runOnUiThread(new Runnable() {
                @Override
                public void run() {
                    a.countRefreshes();
                }
            });
        }
    }

    /** The game's thread, at its end. */
    static void gameEnded() {
        final MainActivity a = current;
        if (a != null) {
            a.runOnUiThread(new Runnable() {
                @Override
                public void run() {
                    a.finish();
                    System.exit(0);
                }
            });
        } else {
            System.exit(0);
        }
    }

    // ---- text entry (source/platform/android/app.cpp textInput)

    private static volatile int textState;              // 0 open, 1 entered, 2 cancelled
    private static volatile byte[] textAnswer;

    static int textState() {
        return textState;
    }

    static byte[] textAnswer() {
        return textAnswer;
    }

    private static String utf8(byte[] b) {
        try {
            return new String(b, "UTF-8");
        } catch (UnsupportedEncodingException e) {
            return "";
        }
    }

    static void showText(final byte[] hint, final byte[] initial, final boolean number, final int max, final boolean notBlank) {
        textState = 0;
        textAnswer = null;
        final MainActivity a = current;
        if (a == null) {
            textState = 2;
            return;
        }
        a.runOnUiThread(new Runnable() {
            @Override
            public void run() {
                a.textDialog(utf8(hint), utf8(initial), number, max, notBlank);
            }
        });
    }

    private void textDialog(final String hint, String initial, final boolean number, final int max, final boolean notBlank) {
        final EditText edit = new EditText(this);
        edit.setSingleLine(true);
        edit.setInputType(number ? InputType.TYPE_CLASS_NUMBER | InputType.TYPE_NUMBER_FLAG_SIGNED
                : InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS);
        edit.setImeOptions(EditorInfo.IME_ACTION_DONE | EditorInfo.IME_FLAG_NO_EXTRACT_UI);
        edit.setFilters(new InputFilter[] {new InputFilter.LengthFilter(max)});
        edit.setText(initial);
        edit.setSelection(edit.getText().length());
        final AlertDialog d = new AlertDialog.Builder(this).setTitle(hint).setView(edit)
                .setPositiveButton(android.R.string.ok, new DialogInterface.OnClickListener() {
                    @Override
                    public void onClick(DialogInterface dialog, int which) {
                        String s = edit.getText().toString();
                        if (notBlank && s.trim().length() == 0) {
                            textDialog(hint, "", number, max, true);
                            return;
                        }
                        try {
                            textAnswer = s.getBytes("UTF-8");
                        } catch (UnsupportedEncodingException e) {
                            textAnswer = new byte[0];
                        }
                        textState = 1;
                    }
                })
                .setNegativeButton(android.R.string.cancel, new DialogInterface.OnClickListener() {
                    @Override
                    public void onClick(DialogInterface dialog, int which) {
                        textState = 2;
                    }
                })
                .setOnCancelListener(new DialogInterface.OnCancelListener() {
                    @Override
                    public void onCancel(DialogInterface dialog) {
                        textState = 2;
                    }
                }).create();
        d.getWindow().setSoftInputMode(WindowManager.LayoutParams.SOFT_INPUT_STATE_VISIBLE);
        // the keyboard's Done key takes the text at once, without going to the OK button as well
        edit.setOnEditorActionListener(new android.widget.TextView.OnEditorActionListener() {
            @Override
            public boolean onEditorAction(android.widget.TextView v, int action, KeyEvent event) {
                if (action != EditorInfo.IME_ACTION_DONE)
                    return false;
                android.widget.Button ok = d.getButton(DialogInterface.BUTTON_POSITIVE);
                return ok != null && ok.performClick();
            }
        });
        d.show();
    }

    // ---- movies (source/platform/android/movie.cpp): called on the game's thread

    private static final Object MOVIE = new Object();
    private static MediaPlayer player;
    private static SurfaceTexture picture;
    private static volatile boolean movieEnded;
    private static boolean moviePaused;
    private static volatile int fresh;

    static boolean movieOpen(String path, int texture) {
        synchronized (MOVIE) {
            try {
                movieEnded = false;
                moviePaused = false;
                fresh = 0;
                picture = new SurfaceTexture(texture);
                picture.setOnFrameAvailableListener(new SurfaceTexture.OnFrameAvailableListener() {
                    @Override
                    public void onFrameAvailable(SurfaceTexture s) {
                        fresh++;
                    }
                });
                player = new MediaPlayer();
                player.setAudioStreamType(AudioManager.STREAM_MUSIC);
                player.setDataSource(path);
                Surface s = new Surface(picture);
                player.setSurface(s);
                s.release();
                player.setOnCompletionListener(new MediaPlayer.OnCompletionListener() {
                    @Override
                    public void onCompletion(MediaPlayer p) {
                        movieEnded = true;
                    }
                });
                player.setOnErrorListener(new MediaPlayer.OnErrorListener() {
                    @Override
                    public boolean onError(MediaPlayer p, int what, int extra) {
                        Log.w(TAG, "movie: error " + what + ", " + extra);
                        movieEnded = true;
                        return true;
                    }
                });
                player.prepare();
                player.start();
                return true;
            } catch (Exception e) {
                Log.w(TAG, "movie: " + path, e);
                movieClose();
                return false;
            }
        }
    }

    static boolean movieGoes() {
        return player != null && !movieEnded;
    }

    static int moviePicture(float[] matrix) {
        synchronized (MOVIE) {
            if (player == null || fresh == 0) {
                return 0;
            }
            fresh = 0;
            picture.updateTexImage();
            picture.getTransformMatrix(matrix);
            return player.getVideoWidth() << 16 | player.getVideoHeight();
        }
    }

    static void movieClose() {
        synchronized (MOVIE) {
            if (player != null) {
                player.release();
            }
            player = null;
            if (picture != null) {
                picture.release();
            }
            picture = null;
        }
    }
}
