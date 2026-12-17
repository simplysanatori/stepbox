package dev.sana.stepbox;

/** JNI surface of libstepbox.so (native/jni.cpp). All calls come from the UI thread. */
final class Engine {
    static { System.loadLibrary("stepbox"); }
    static final int TRACKS = 12, STEPS = 16, PATTERNS = 8, PARAMS = 3, FX = 3, KEYS = 25;
    static final float BPM_MIN = 60f, BPM_MAX = 200f, SWING_MIN = 50f, SWING_MAX = 75f;

    static native void start();
    static native void stop();
    static native void setPlaying(boolean p);
    static native boolean isPlaying();
    static native void setBpm(float bpm);
    static native float getBpm();
    static native void setSwing(float percent);
    static native float getSwing();
    static native int curStep();

    static native int getStep(int track, int step);
    static native void clearTrack(int track);
    static native void setStepIn(int pattern, int track, int step, int value);
    static native void toggleStepIn(int pattern, int track, int step, int key);
    static native void copyPattern(int from, int to);
    static native void setChain(boolean on);
    static native boolean getChain();
    static native void setBari(boolean on);
    static native boolean getBari();
    static native void setPattern(int p);
    static native int getPattern();
    static native boolean patternEmpty(int p);
    static native void loadStarter(int pattern);
    static native void resetSounds();
    static native void snapshot();
    static native boolean undo();
    static native boolean canUndo();

    static native void setParam(int track, int index, float value);
    static native float getParam(int track, int index);
    static native void setMute(int track, boolean m);
    static native boolean getMute(int track);
    static native void setFx(int index, boolean on);
    static native boolean getFx(int index);
    static native void noteOn(int track, int key, boolean record);
    static native void noteOff(int track);
    static native void allNotesOff();

    static native void setTrack(int track);
    static native int getTrack();
    static native int lastKey(int track);

    static native String saveState();
    static native boolean loadState(String s);
    static native String debugState();

    // audio recording: the take goes to a WAV file in app storage
    static final int REC_IDLE = 0, REC_ARMED = 1, REC_RECORDING = 2, REC_TAIL = 3, REC_ENDED = 4;
    static final int END_STOPPED = 0, END_OVERRUN = 1, END_CAP = 2, END_DISK_FULL = 3, END_INTERRUPTED = 4, END_CANCELLED = 5;
    static native boolean recArm(String path);
    static native void recStop();
    static native int recState();
    static native float recSeconds();
    static native long[] recCollect();  // {end, frames, sample rate} once finished, else null
    static native long wavRepair(String path);

    // writing a take to Music/Stepbox
    static final int FORMAT_M4A = 0, FORMAT_WAV = 1;
    static final int EXPORT_OK = 0, EXPORT_READ_ERROR = 1, EXPORT_ENCODER_ERROR = 2, EXPORT_NO_SPACE = 3,
            EXPORT_CHECK_FAILED = 4, EXPORT_CANCELLED = 5;
    static native boolean exportStart(String wavPath, int fd, int format);  // takes the fd
    static native float exportProgress();
    static native void exportCancel();
    static native int exportResult();  // -1 while running

    // saved songs; names are UTF-8 bytes
    static native byte[] songList(String dir);
    static native byte[] songClean(byte[] name);
    static native String songSave(String dir, String id, byte[] name, long now);
    static native boolean songOpen(String dir, String id);
    static native boolean songRename(String dir, String id, byte[] name);
    static native boolean songDelete(String dir, String id);
    static native long songDigest();
    static native long defaultDigest();

    private Engine() {}
}
