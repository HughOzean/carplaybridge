#include "bootstrap.h"
#include "engine.h"
#include "android_tls.h"
#include <jni.h>
#include <mutex>
#include <poll.h>
namespace {
JavaVM *vm = nullptr;
jclass bridge = nullptr;
jmethodID eventMethod = nullptr;
jmethodID endpointMethod = nullptr;
std::mutex bridgeMutex, bootstrapMutex;
uint64_t nextBootstrap = 1;
std::map<uint64_t, std::unique_ptr<cpw::BootstrapClient>> bootstraps;
std::mutex engineMutex;
std::unique_ptr<cpw::Engine> engine;
bool initialize(JNIEnv *env, jclass cls) {
  std::lock_guard lock(bridgeMutex);
  if (!bridge) {
    bridge = static_cast<jclass>(env->NewGlobalRef(cls));
    eventMethod = env->GetStaticMethodID(
        cls, "onNativeEvent", "(Ljava/lang/String;Ljava/lang/String;)V");
    endpointMethod = env->GetStaticMethodID(cls, "onBootstrapEndpoint",
                                            "(Ljava/lang/String;)V");
  }
  return bridge && eventMethod && endpointMethod;
}
std::string string(JNIEnv *env, jstring value) {
  if (!value)
    return {};
  auto p = env->GetStringUTFChars(value, nullptr);
  if (!p)
    return {};
  std::string s = p;
  env->ReleaseStringUTFChars(value, p);
  return s;
}
void event(const std::string &code, const std::string &detail) {
  JNIEnv *env = nullptr;
  bool attached =
      vm->GetEnv(reinterpret_cast<void **>(&env), JNI_VERSION_1_6) != JNI_OK;
  if (attached && vm->AttachCurrentThread(&env, nullptr) != JNI_OK)
    return;
  auto a = env->NewStringUTF(code.c_str()),
       b = env->NewStringUTF(detail.c_str());
  if (a && b)
    env->CallStaticVoidMethod(bridge, eventMethod, a, b);
  if (env->ExceptionCheck()) {
    env->ExceptionDescribe();
    env->ExceptionClear();
  }
  if (a)
    env->DeleteLocalRef(a);
  if (b)
    env->DeleteLocalRef(b);
  if (attached)
    vm->DetachCurrentThread();
}
void endpoint(const cpw::Json &value) {
  JNIEnv *env = nullptr;
  bool attached =
      vm->GetEnv(reinterpret_cast<void **>(&env), JNI_VERSION_1_6) != JNI_OK;
  if (attached && vm->AttachCurrentThread(&env, nullptr) != JNI_OK)
    return;
  auto s = value.dump(true);
  auto data = env->NewStringUTF(s.c_str());
  if (data)
    env->CallStaticVoidMethod(bridge, endpointMethod, data);
  if (env->ExceptionCheck()) {
    env->ExceptionDescribe();
    env->ExceptionClear();
  }
  if (data)
    env->DeleteLocalRef(data);
  if (attached)
    vm->DetachCurrentThread();
}
} // namespace
extern "C" JNIEXPORT jint JNICALL JNI_OnLoad(JavaVM *value, void *) {
  vm = value;
  return JNI_VERSION_1_6;
}
extern "C" JNIEXPORT void JNICALL
Java_com_playbridge_app_NativeBridge_startWithCapture(JNIEnv *env, jclass cls,
                                                    jstring host, jint port,
                                                    jstring directory,
                                                    jstring device,
                                                    jint source,
                                                    jstring capture) {
  std::lock_guard lock(engineMutex);
  try {
    if (!initialize(env, cls))
      return;
    if (engine)
      engine->stop();
    engine = std::make_unique<cpw::Engine>(string(env, host), port,
                                           string(env, directory),
                                           string(env, device), event, source,
                                           string(env, capture),
                                           source == 1 ? cpw::androidTlsFactory(env, vm) : cpw::AapTlsFactory{});
    engine->start();
  } catch (const std::exception &e) {
    event("error", e.what());
  }
}
extern "C" JNIEXPORT void JNICALL
Java_com_playbridge_app_NativeBridge_stop(JNIEnv *, jclass) {
  std::lock_guard lock(engineMutex);
  if (engine)
    engine->stop();
  engine.reset();
}
extern "C" JNIEXPORT jstring JNICALL
Java_com_playbridge_app_NativeBridge_androidAutoProbe(JNIEnv *env,
                                                               jclass,
                                                               jint duration) {
  cpw::Json result = {{"videoFrames", 0}, {"videoBytes", 0},
                      {"mediaPcmBytes", 0}, {"speechPcmBytes", 0},
                      {"systemPcmBytes", 0}, {"authenticated", false}};
  try {
    cpw::Network net;
    cpw::AndroidAuto source(cpw::androidTlsFactory(env, vm));
    int fd = net.tcp("127.0.0.1", 5277, 3000);
    source.write = [&](cpw::View b) { net.write(fd, b); };
    source.video = [&](cpw::View b) {
      result["videoFrames"] = result["videoFrames"].get<uint64_t>() + 1;
      result["videoBytes"] = result["videoBytes"].get<uint64_t>() + b.size();
    };
    source.audio = [&](cpw::View b, int, int, int channel) {
      auto field = channel == 6 ? "mediaPcmBytes" : channel == 4 ? "speechPcmBytes" : "systemPcmBytes";
      result[field] = result[field].get<uint64_t>() + b.size();
    };
    source.start();
    auto started = cpw::nowUs();
    auto deadline = started + uint64_t(std::clamp<int>(duration, 1000, 120000)) * 1000;
    while (cpw::nowUs() < deadline) {
      cpw::check(source.authenticated() || cpw::nowUs() - started < 15000000,
                 "AAP probe handshake timeout");
      pollfd p{fd, POLLIN, 0};
      int ready = poll(&p, 1, 50);
      cpw::check(ready >= 0, "AAP probe poll");
      if (ready) source.feed(net.read(fd));
      result["authenticated"] = source.authenticated();
      source.drain();
    }
  } catch (const std::exception &e) { result["error"] = e.what(); }
  auto json = result.dump(true);
  cpw::log("AAP_PROBE " + json);
  return env->NewStringUTF(json.c_str());
}
extern "C" JNIEXPORT jlong JNICALL
Java_com_playbridge_app_NativeBridge_bootstrapOpen(JNIEnv *env,
                                                            jclass cls,
                                                            jstring device) {
  try {
    if (!initialize(env, cls))
      return 0;
    std::lock_guard lock(bootstrapMutex);
    auto id = nextBootstrap++;
    bootstraps[id] =
        std::make_unique<cpw::BootstrapClient>(string(env, device), [id](const cpw::Json &value) {
          auto tagged = value;
          tagged["bootstrapSession"] = id;
          endpoint(tagged);
        });
    return id;
  } catch (const std::exception &e) {
    cpw::log(std::string("Bluetooth bootstrap: ") + e.what());
    return 0;
  }
}
extern "C" JNIEXPORT jbyteArray JNICALL
Java_com_playbridge_app_NativeBridge_bootstrapFeed(JNIEnv *env, jclass,
                                                            jlong id,
                                                            jbyteArray data,
                                                            jlong now) {
  try {
    std::lock_guard lock(bootstrapMutex);
    auto found = bootstraps.find(id);
    if (found == bootstraps.end())
      return nullptr;
    jsize n = data ? env->GetArrayLength(data) : 0;
    cpw::check(n <= 65535, "Bluetooth input limit");
    cpw::Bytes input(n);
    if (n)
      env->GetByteArrayRegion(data, 0, n,
                              reinterpret_cast<jbyte *>(input.data()));
    auto output = found->second->feed(input, now);
    auto result = env->NewByteArray(output.size());
    if (result && !output.empty())
      env->SetByteArrayRegion(result, 0, output.size(),
                              reinterpret_cast<const jbyte *>(output.data()));
    return result;
  } catch (const std::exception &e) {
    cpw::log(std::string("Bluetooth bootstrap: ") + e.what());
    return nullptr;
  }
}
extern "C" JNIEXPORT void JNICALL
Java_com_playbridge_app_NativeBridge_bootstrapClose(JNIEnv *, jclass,
                                                             jlong id) {
  std::lock_guard lock(bootstrapMutex);
  bootstraps.erase(id);
}
