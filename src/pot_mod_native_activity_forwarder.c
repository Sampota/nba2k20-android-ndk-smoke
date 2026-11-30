#include <android/log.h>
#include <android/native_activity.h>
#include <dlfcn.h>
#include <jni.h>
#include <pthread.h>
#include <stddef.h>

#define POT_FORWARD_TAG "PotModMainForwarder"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, POT_FORWARD_TAG, __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, POT_FORWARD_TAG, __VA_ARGS__)

typedef void (*OriginalActivityOnCreate)(
    ANativeActivity *, void *, size_t);
typedef jint (*OriginalJniOnLoad)(JavaVM *, void *);

static pthread_mutex_t g_original_mutex = PTHREAD_MUTEX_INITIALIZER;
static void *g_original_handle = NULL;
static OriginalActivityOnCreate g_original_activity_on_create = NULL;
static OriginalJniOnLoad g_original_jni_on_load = NULL;
static int g_original_state = 0;  /* 0=not tried, 1=ready, -1=failed */

static int ensure_original_loaded(void) {
    pthread_mutex_lock(&g_original_mutex);

    if (g_original_state == 0) {
        dlerror();
        g_original_handle = dlopen(
            "libnba_orig.so", RTLD_NOW | RTLD_NOLOAD);
        if (g_original_handle == NULL) {
            /* DT_NEEDED should load it first; this is a safe fallback. */
            g_original_handle = dlopen(
                "libnba_orig.so", RTLD_NOW | RTLD_LOCAL);
        }

        if (g_original_handle == NULL) {
            const char *error = dlerror();
            LOGE("Cannot load original game ELF libnba_orig.so: %s",
                 error != NULL ? error : "unknown linker error");
            g_original_state = -1;
        } else {
            dlerror();
            g_original_activity_on_create =
                (OriginalActivityOnCreate)dlsym(
                    g_original_handle, "ANativeActivity_onCreate");
            const char *activity_error = dlerror();

            dlerror();
            g_original_jni_on_load =
                (OriginalJniOnLoad)dlsym(
                    g_original_handle, "JNI_OnLoad");
            const char *jni_error = dlerror();

            if (g_original_activity_on_create == NULL ||
                activity_error != NULL ||
                g_original_jni_on_load == NULL ||
                jni_error != NULL) {
                LOGE("Original startup exports missing: activity=%p (%s), "
                     "JNI_OnLoad=%p (%s)",
                     (void *)g_original_activity_on_create,
                     activity_error != NULL ? activity_error : "null",
                     (void *)g_original_jni_on_load,
                     jni_error != NULL ? jni_error : "null");
                g_original_state = -1;
            } else {
                LOGI("Original game startup exports resolved from libnba_orig.so");
                g_original_state = 1;
            }
        }
    }

    const int result = g_original_state;
    pthread_mutex_unlock(&g_original_mutex);
    return result;
}

__attribute__((visibility("default")))
jint JNI_OnLoad(JavaVM *vm, void *reserved) {
    if (ensure_original_loaded() != 1) {
        LOGE("JNI_OnLoad forwarding unavailable");
        return JNI_ERR;
    }

    const jint version = g_original_jni_on_load(vm, reserved);
    LOGI("Forwarded original JNI_OnLoad; result=0x%x", (unsigned int)version);
    return version;
}

__attribute__((visibility("default")))
void ANativeActivity_onCreate(
    ANativeActivity *activity, void *saved_state, size_t saved_state_size) {
    if (ensure_original_loaded() != 1) {
        LOGE("ANativeActivity_onCreate forwarding unavailable");
        return;
    }

    LOGI("Forwarding NativeActivity startup to original NBA 2K20 ELF");
    g_original_activity_on_create(activity, saved_state, saved_state_size);
}
