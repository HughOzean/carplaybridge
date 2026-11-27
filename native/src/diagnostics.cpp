// The NDK's static libc++abi default terminate handler pulls in the complete
// C++ name demangler. No application code needs demangling. Keep its documented
// failure path (raw type name plus what()) instead, without disabling exceptions
// or unwinding. --wrap affects references within this library only.
#ifdef __ANDROID__
#include <cstddef>
extern "C" __attribute__((visibility("hidden"))) char *
__wrap___cxa_demangle(const char *, char *, std::size_t *, int *status) {
  if (status) *status = -2;
  return nullptr;
}
#endif
