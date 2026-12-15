// JNI glue between the Kotlin app and the portable emulator core.
#include <jni.h>

#include <memory>
#include <string>
#include <vector>

#include "emu/core.h"

namespace {

struct Session {
    std::unique_ptr<emu::Core> core;
};

Session* session(jlong handle) { return reinterpret_cast<Session*>(handle); }

std::vector<uint8_t> toVector(JNIEnv* env, jbyteArray array) {
    jsize len = env->GetArrayLength(array);
    std::vector<uint8_t> out(static_cast<size_t>(len));
    env->GetByteArrayRegion(array, 0, len, reinterpret_cast<jbyte*>(out.data()));
    return out;
}

jbyteArray toJava(JNIEnv* env, const std::vector<uint8_t>& data) {
    jbyteArray array = env->NewByteArray(jsize(data.size()));
    env->SetByteArrayRegion(array, 0, jsize(data.size()), reinterpret_cast<const jbyte*>(data.data()));
    return array;
}

}  // namespace

extern "C" {

// Returns a handle, or 0 on failure. On failure `errorOut[0]` receives the message.
JNIEXPORT jlong JNICALL Java_dev_handheldemu_NativeCore_nativeCreate(JNIEnv* env, jclass, jbyteArray rom,
                                                                      jstring fileName, jobjectArray errorOut) {
    std::vector<uint8_t> data = toVector(env, rom);
    const char* name = env->GetStringUTFChars(fileName, nullptr);
    emu::System sys = emu::detectSystem(data, name);
    env->ReleaseStringUTFChars(fileName, name);

    auto s = std::make_unique<Session>();
    s->core = emu::createCore(sys);
    std::string error;
    if (!s->core) error = "This file does not look like a GB, GBC or GBA ROM";
    else if (!s->core->loadRom(data)) error = s->core->error();
    if (!error.empty()) {
        env->SetObjectArrayElement(errorOut, 0, env->NewStringUTF(error.c_str()));
        return 0;
    }
    return reinterpret_cast<jlong>(s.release());
}

JNIEXPORT void JNICALL Java_dev_handheldemu_NativeCore_nativeDestroy(JNIEnv*, jclass, jlong handle) {
    delete session(handle);
}

JNIEXPORT jint JNICALL Java_dev_handheldemu_NativeCore_nativeWidth(JNIEnv*, jclass, jlong handle) {
    return session(handle)->core->width();
}

JNIEXPORT jint JNICALL Java_dev_handheldemu_NativeCore_nativeHeight(JNIEnv*, jclass, jlong handle) {
    return session(handle)->core->height();
}

JNIEXPORT jdouble JNICALL Java_dev_handheldemu_NativeCore_nativeFps(JNIEnv*, jclass, jlong handle) {
    return session(handle)->core->framesPerSecond();
}

JNIEXPORT jint JNICALL Java_dev_handheldemu_NativeCore_nativeSampleRate(JNIEnv*, jclass, jlong handle) {
    return session(handle)->core->audioSampleRate();
}

JNIEXPORT jstring JNICALL Java_dev_handheldemu_NativeCore_nativeSystemName(JNIEnv* env, jclass, jlong handle) {
    return env->NewStringUTF(emu::systemName(session(handle)->core->system()));
}

// Runs one frame and copies the ARGB framebuffer into `pixels`.
JNIEXPORT void JNICALL Java_dev_handheldemu_NativeCore_nativeRunFrame(JNIEnv* env, jclass, jlong handle,
                                                                       jint buttons, jintArray pixels) {
    emu::Core& core = *session(handle)->core;
    core.setButtons(uint32_t(buttons));
    core.runFrame();
    env->SetIntArrayRegion(pixels, 0, core.width() * core.height(),
                           reinterpret_cast<const jint*>(core.framebuffer()));
}

// Copies pending stereo samples into `out`; returns the number of shorts written.
JNIEXPORT jint JNICALL Java_dev_handheldemu_NativeCore_nativeDrainAudio(JNIEnv* env, jclass, jlong handle,
                                                                         jshortArray out) {
    jsize capacity = env->GetArrayLength(out);
    std::vector<int16_t> tmp(static_cast<size_t>(capacity));
    size_t frames = session(handle)->core->drainAudio(tmp.data(), size_t(capacity / 2));
    env->SetShortArrayRegion(out, 0, jsize(frames * 2), tmp.data());
    return jint(frames * 2);
}

JNIEXPORT jbyteArray JNICALL Java_dev_handheldemu_NativeCore_nativeGetSaveRam(JNIEnv* env, jclass, jlong handle) {
    return toJava(env, session(handle)->core->saveRam());
}

JNIEXPORT void JNICALL Java_dev_handheldemu_NativeCore_nativeSetSaveRam(JNIEnv* env, jclass, jlong handle,
                                                                         jbyteArray data) {
    session(handle)->core->loadSaveRam(toVector(env, data));
}

JNIEXPORT jbyteArray JNICALL Java_dev_handheldemu_NativeCore_nativeSaveState(JNIEnv* env, jclass, jlong handle) {
    return toJava(env, session(handle)->core->saveState());
}

JNIEXPORT jboolean JNICALL Java_dev_handheldemu_NativeCore_nativeLoadState(JNIEnv* env, jclass, jlong handle,
                                                                           jbyteArray data) {
    return session(handle)->core->loadState(toVector(env, data)) ? JNI_TRUE : JNI_FALSE;
}

// Optional user-supplied BIOS dump. Returns false if this system cannot use it.
JNIEXPORT jboolean JNICALL Java_dev_handheldemu_NativeCore_nativeLoadBios(JNIEnv* env, jclass, jlong handle,
                                                                          jbyteArray data) {
    return session(handle)->core->loadBios(toVector(env, data)) ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT void JNICALL Java_dev_handheldemu_NativeCore_nativeReset(JNIEnv*, jclass, jlong handle) {
    session(handle)->core->reset();
}

}  // extern "C"
