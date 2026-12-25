#pragma once

// Included inside namespace iplug by the harness copy of IPlugTimer.h. The test
// fires the timers itself, standing in for the host's message loop. The standard
// headers it needs come from LinuxPrelude.h, since they can't be included here.

class ManualTimer final : public Timer {
 public:
  explicit ManualTimer(ITimerFunction function) : function_(std::move(function)) {
    timers().push_back(this);
  }
  ~ManualTimer() override { Stop(); }
  void Stop() override { std::erase(timers(), this); }

  static void fireAll() {
    for (auto* timer : std::vector(timers())) {
      timer->function_(*timer);
    }
  }

 private:
  static std::vector<ManualTimer*>& timers() {
    static std::vector<ManualTimer*> instances;
    return instances;
  }

  ITimerFunction function_;
};
