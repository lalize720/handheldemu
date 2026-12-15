// JNI glue between the Kotlin app and the portable emulator core.
#include <jni.h>

#include <memory>
#include <string>
#include <vector>

#include "emu/core.h"
#include "emu/rewind.h"

namespace {

struct Session {
    std::unique_ptr<emu::Core> core;
    std::unique_ptr<emu::Rewinder> rewind;  // null while rewind is off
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
    if (session(handle)->rewind) session(handle)->rewind->onFrame();
    env->SetIntArrayRegion(pixels, 0, core.width() * core.height(),
                           reinterpret_cast<const jint*>(core.framebuffer()));
}

// Rewind: keep `seconds` of history (0 turns it off and frees the memory).
JNIEXPORT void JNICALL Java_dev_handheldemu_NativeCore_nativeSetRewind(JNIEnv*, jclass, jlong handle, jdouble seconds) {
    Session* s = session(handle);
    if (seconds <= 0) s->rewind.reset();
    else s->rewind = std::make_unique<emu::Rewinder>(*s->core, seconds);
}

// Goes back a little and copies the picture from then. False when there is no history left.
JNIEXPORT jboolean JNICALL Java_dev_handheldemu_NativeCore_nativeRewindStep(JNIEnv* env, jclass, jlong handle,
                                                                           jintArray pixels) {
    Session* s = session(handle);
    if (!s->rewind || !s->rewind->stepBack()) return JNI_FALSE;
    env->SetIntArrayRegion(pixels, 0, s->core->width() * s->core->height(),
                           reinterpret_cast<const jint*>(s->core->framebuffer()));
    return JNI_TRUE;
}

// Network link play: the cartridge clock follows emulated time from `seconds`.
JNIEXPORT void JNICALL Java_dev_handheldemu_NativeCore_nativeSetFixedClock(JNIEnv*, jclass, jlong handle,
                                                                           jlong seconds) {
    session(handle)->core->setFixedClock(int64_t(seconds));
}

// Link cable between two sessions in this process. Returns false if the games can't be
// linked (a GB/GBC game can only link with GB/GBC, GBA with GBA).
JNIEXPORT jboolean JNICALL Java_dev_handheldemu_NativeCore_nativeLink(JNIEnv*, jclass, jlong a, jlong b) {
    return emu::linkCores(*session(a)->core, *session(b)->core) ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT void JNICALL Java_dev_handheldemu_NativeCore_nativeUnlink(JNIEnv*, jclass, jlong a, jlong b) {
    emu::unlinkCores(*session(a)->core, *session(b)->core);
}

// Runs both linked games for one frame in lockstep and copies both framebuffers.
JNIEXPORT void JNICALL Java_dev_handheldemu_NativeCore_nativeRunLinkedFrame(JNIEnv* env, jclass, jlong a, jlong b,
                                                                             jint buttonsA, jint buttonsB,
                                                                             jintArray pixelsA, jintArray pixelsB) {
    emu::Core& ca = *session(a)->core;
    emu::Core& cb = *session(b)->core;
    ca.setButtons(uint32_t(buttonsA));
    cb.setButtons(uint32_t(buttonsB));
    emu::runLinkedFrame(ca, cb);
    env->SetIntArrayRegion(pixelsA, 0, ca.width() * ca.height(), reinterpret_cast<const jint*>(ca.framebuffer()));
    env->SetIntArrayRegion(pixelsB, 0, cb.width() * cb.height(), reinterpret_cast<const jint*>(cb.framebuffer()));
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
    Session* s = session(handle);
    bool ok = s->core->loadState(toVector(env, data));
    if (ok && s->rewind) s->rewind->clear();  // the history belongs to the old timeline
    return ok ? JNI_TRUE : JNI_FALSE;
}

// Optional user-supplied BIOS dump. Returns false if this system cannot use it.
JNIEXPORT jboolean JNICALL Java_dev_handheldemu_NativeCore_nativeLoadBios(JNIEnv* env, jclass, jlong handle,
                                                                          jbyteArray data) {
    return session(handle)->core->loadBios(toVector(env, data)) ? JNI_TRUE : JNI_FALSE;
}

// Cheats: replaces the active cheats. Returns "" or a message about the first bad one.
JNIEXPORT jstring JNICALL Java_dev_handheldemu_NativeCore_nativeSetCheats(JNIEnv* env, jclass, jlong handle,
                                                                         jobjectArray codes) {
    std::vector<std::string> list;
    jsize n = env->GetArrayLength(codes);
    for (jsize i = 0; i < n; ++i) {
        auto s = static_cast<jstring>(env->GetObjectArrayElement(codes, i));
        const char* chars = env->GetStringUTFChars(s, nullptr);
        list.emplace_back(chars);
        env->ReleaseStringUTFChars(s, chars);
        env->DeleteLocalRef(s);
    }
    return env->NewStringUTF(session(handle)->core->setCheats(list).c_str());
}

// Checks one cheat's code for this game's system: "" if usable, else a message.
JNIEXPORT jstring JNICALL Java_dev_handheldemu_NativeCore_nativeCheckCheat(JNIEnv* env, jclass, jlong handle,
                                                                          jstring code) {
    const char* chars = env->GetStringUTFChars(code, nullptr);
    std::string result = emu::checkCheat(session(handle)->core->system(), chars);
    env->ReleaseStringUTFChars(code, chars);
    return env->NewStringUTF(result.c_str());
}

JNIEXPORT void JNICALL Java_dev_handheldemu_NativeCore_nativeReset(JNIEnv*, jclass, jlong handle) {
    session(handle)->core->reset();
    if (session(handle)->rewind) session(handle)->rewind->clear();
}

}  // extern "C"
