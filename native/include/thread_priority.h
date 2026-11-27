#pragma once
#include "protocol.h"
#ifdef __ANDROID__
#include <pthread.h>
#include <sys/resource.h>
#endif
namespace cpw {
inline void mediaThread(const char *name, int priority) {
#ifdef __ANDROID__
  pthread_setname_np(pthread_self(), name);
  if (setpriority(PRIO_PROCESS, 0, priority) != 0)
    log(std::string(name) + " priority unavailable");
#else
  (void)name;
  (void)priority;
#endif
}
} // namespace cpw
