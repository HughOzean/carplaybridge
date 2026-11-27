#pragma once
#include "android_auto.h"
#include <jni.h>
namespace cpw {
AapTlsFactory androidTlsFactory(JNIEnv *env, JavaVM *vm);
}
