#include "android_tls.h"
#include "android_auto_test_identity.h"

namespace cpw {
namespace {
JNIEnv *environment(JavaVM *vm) {
  struct Attachment {
    JavaVM *vm;
    JNIEnv *env = nullptr;
    bool attached = false;
    explicit Attachment(JavaVM *value) : vm(value) {
      attached = vm->GetEnv(reinterpret_cast<void **>(&env), JNI_VERSION_1_6) != JNI_OK;
      check(!attached || vm->AttachCurrentThread(&env, nullptr) == JNI_OK, "Attach system TLS worker");
    }
    ~Attachment() { if (attached) vm->DetachCurrentThread(); }
  };
  thread_local Attachment attachment(vm);
  return attachment.env;
}
void checked(JNIEnv *env) {
  if (env->ExceptionCheck()) {
    env->ExceptionDescribe();
    env->ExceptionClear();
    throw std::runtime_error("Android Auto system TLS failed. Check the TLS log");
  }
}
struct Binding {
  JavaVM *vm;
  jclass type = nullptr;
  jmethodID create, handshake, complete, encrypt, decrypt;
  Binding(JNIEnv *env, JavaVM *value) : vm(value) {
    auto local = env->FindClass("com/playbridge/app/AndroidAutoTls");
    checked(env);
    check(local != nullptr, "System TLS class missing");
    type = static_cast<jclass>(env->NewGlobalRef(local));
    env->DeleteLocalRef(local);
    create = env->GetStaticMethodID(type, "create", "(Ljava/lang/String;Ljava/lang/String;)Lcom/playbridge/app/AndroidAutoTls;");
    handshake = env->GetMethodID(type, "handshake", "([B)[B");
    complete = env->GetMethodID(type, "complete", "()Z");
    encrypt = env->GetMethodID(type, "encrypt", "([B)[B");
    decrypt = env->GetMethodID(type, "decrypt", "([B)[B");
    checked(env);
    check(type && create && handshake && complete && encrypt && decrypt, "System TLS methods missing");
  }
  ~Binding() { if (type) environment(vm)->DeleteGlobalRef(type); }
};
class SystemTls final : public AapTls {
  std::shared_ptr<Binding> binding_;
  jobject session_ = nullptr;
  Bytes call(jmethodID method, View bytes) {
    auto env = environment(binding_->vm);
    check(env->PushLocalFrame(4) == 0, "System TLS JNI frame");
    try {
      auto input = env->NewByteArray(bytes.size());
      checked(env);
      check(input != nullptr, "System TLS input allocation");
      if (!bytes.empty()) env->SetByteArrayRegion(input, 0, bytes.size(), reinterpret_cast<const jbyte *>(bytes.data()));
      auto output = static_cast<jbyteArray>(env->CallObjectMethod(session_, method, input));
      checked(env);
      check(output != nullptr, "System TLS returned no data");
      auto count = env->GetArrayLength(output);
      check(count <= 128 * 1024, "System TLS output limit");
      Bytes result(count);
      if (count) env->GetByteArrayRegion(output, 0, count, reinterpret_cast<jbyte *>(result.data()));
      checked(env);
      env->PopLocalFrame(nullptr);
      return result;
    } catch (...) { env->PopLocalFrame(nullptr); throw; }
  }
public:
  explicit SystemTls(std::shared_ptr<Binding> binding) : binding_(std::move(binding)) {
    auto env = environment(binding_->vm);
    check(env->PushLocalFrame(4) == 0, "System TLS identity frame");
    try {
      auto cert = env->NewStringUTF(aapTestCert), key = env->NewStringUTF(aapTestKey);
      checked(env);
      auto local = env->CallStaticObjectMethod(binding_->type, binding_->create, cert, key);
      checked(env);
      check(local != nullptr, "System TLS initialization failed");
      session_ = env->NewGlobalRef(local);
      checked(env);
      check(session_ != nullptr, "System TLS session allocation");
      env->PopLocalFrame(nullptr);
    } catch (...) { env->PopLocalFrame(nullptr); throw; }
  }
  ~SystemTls() override { if (session_) environment(binding_->vm)->DeleteGlobalRef(session_); }
  Bytes handshake(View input) override { return call(binding_->handshake, input); }
  bool complete() override {
    auto env = environment(binding_->vm);
    bool complete = env->CallBooleanMethod(session_, binding_->complete);
    checked(env);
    return complete;
  }
  Bytes encrypt(View plain) override { return call(binding_->encrypt, plain); }
  Bytes decrypt(View wire) override { return call(binding_->decrypt, wire); }
};
} // namespace
AapTlsFactory androidTlsFactory(JNIEnv *env, JavaVM *vm) {
  auto binding = std::make_shared<Binding>(env, vm);
  return [binding] { return std::make_unique<SystemTls>(binding); };
}
} // namespace cpw
