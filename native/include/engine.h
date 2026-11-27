#pragma once
#include "protocol.h"
#include "android_auto.h"
#include "carlife.h"
#include <deque>
namespace cpw {
class Engine {
  Network net_;
  std::thread main_;
  std::vector<std::thread> workers_;
  std::function<void(const std::string &, const std::string &)> notify_;
  std::string host_, directory_, device_;
  std::unique_ptr<AndroidAuto> androidAuto_;
  std::unique_ptr<CarLife> carlife_;
  bool localCarLife_ = false;
  int canvasW_ = 1920, canvasH_ = 1080;
  std::unique_ptr<FILE, decltype(&std::fclose)> capture_{nullptr, std::fclose};
  size_t captured_ = 0;
  int port_ = 7100, videoFd_ = -1, audioFd_ = -1, syncFd_ = -1, ctrlFd_ = -1,
      cmdFd_ = -1;
  std::atomic<int> width_{1920}, height_{1080};
  int displayW_ = 1920, displayH_ = 1080;
  Bytes videoKey_, audioKey_, sps_, pps_, seed_;
  std::mutex cipherMutex_, commandMutex_, touchMutex_, screenMutex_,
      audioMutex_;
  std::deque<int16_t> media_, tts_;
  bool touchDown_ = false;
  int lastX_ = 0, lastY_ = 0;
  uint64_t screenCounter_ = 0;
  bool configSent_ = false, waitingIdr_ = true;
  std::atomic<bool> forceKeyframe_{false}, lifeStarted_{false};
  std::atomic<bool> screenOwned_{true}, audioOwned_{true};
  std::atomic<uint64_t> videoFrames_{0}, videoBytes_{0}, audioPackets_{0},
      touches_{0};
  std::atomic<uint64_t> audioInputPackets_{0}, audioStarvedPackets_{0},
      audioLatePackets_{0}, lastMediaInputUs_{0};
  std::atomic<int> audioSourceLevel_{0};
  std::atomic<uint64_t> audioSkippedPackets_{0};
  std::atomic<uint64_t> videoWorkUs_{0};
  void state(const std::string &, const std::string &);
  void worker(std::function<void()> work);
  void run();
  void timing(int fd);
  Json event(const Json &command);
  Json modes();
  void carwith();
  void androidAuto();
  void carlifeRun();
  void carwithCommand();
  void carwithMedia(int fd, int channel);
  void sendCommand(uint32_t kind, View body = {});
  void touch(View report);
  Bytes content(View body, bool encrypt);
  void video(View accessUnit);
  void screenKeepalive();
  void audioInput(View pcm, int rate, int channels, bool tts);
  void audioLoop();

public:
  Engine(std::string host, int port, std::string directory, std::string device,
         std::function<void(const std::string &, const std::string &)> notify,
         int source = 0, std::string capture = {}, AapTlsFactory createTls = {});
  ~Engine();
  void start();
  void stop();
  bool running() const { return !net_.stopped; }
};
} // namespace cpw
