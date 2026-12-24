// Replays wheel input in step mode through WheelJog and compares every message, with its time, to the output
// recorded from the Modulus code. See data/README.md for how the recording was made.

#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iostream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include "grbl_messages.h"
#include "wheel_jog.h"

struct Recorder : WheelJog::Output {
  std::vector<std::string> lines;
  uint32_t now = 0;

  void add(const char *text) { lines.push_back(std::to_string(now) + " " + text); }
  void jog(char axis, float distance, float feed) override {
    char buf[64];
    const JogMove move[] = { { axis, distance } };
    formatJog(buf, sizeof(buf), move, 1, feed);
    add(buf);
  }
  void cancel() override { add("0x85"); }
};

// Turns the wheel at a steady speed for two seconds.
struct Turn : WheelJog::Output {
  float feed = 0, distance = 0;  // feed of the last jog

  Turn(int clicks_per_s, float step, float max_feed) {
    WheelJog wheel(*this, 4);
    const WheelJog::Selection sel = { WheelJog::VELOCITY, 'X', step, max_feed };
    int counts = 0;
    for (uint32_t t = 10; t <= 2000; t += 10) {
      const int total = t * clicks_per_s * 4 / 1000;
      wheel.poll(5000 + t, total - counts, sel, true);
      counts = total;
    }
  }
  void jog(char, float d, float f) override { distance += d; feed = f; }
  void cancel() override {}
};

static bool near(float a, float b) { return std::fabs(a - b) <= 0.05f * b; }

static bool testVelocity() {
  struct { int clicks_per_s; float step, max_feed, feed, distance; } cases[] = {
    { 5, 1, 15000, 1000, 10 },          // the lowest feed, still completes a click before the jog is cancelled
    { 20, 1, 15000, 2004, 40 },         // follows the wheel
    { 50, 1, 15000, 5010, 100 },
    { 100, 1, 15000, 10020, 200 },
    { 200, 1, 15000, 15000, 400 },      // the limit
    { 20, 1, 1500, 1500, 40 },
    { 100, 1, 1500, 1500, 52 },         // no more than the machine can travel at the limit
    { 50, 0.1f, 1500, 501, 10 },        // in proportion to the step
    { 50, 0.001f, 15, 5.01f, 0.1f },
  };
  bool ok = true;
  for (auto &c : cases) {
    const Turn turn(c.clicks_per_s, c.step, c.max_feed);
    if (!near(turn.feed, c.feed) || !near(turn.distance, c.distance)) {
      std::cout << "FAILED velocity mode, " << c.clicks_per_s << " clicks/s of " << c.step << " mm, limit " << c.max_feed
                << ": feed " << turn.feed << ", distance " << turn.distance << "\n";
      ok = false;
    }
  }
  if (ok)
    std::cout << "wheel feed follows the wheel speed\n";
  return ok;
}

int main(int argc, char **argv) {
  const std::string dir = argc > 1 ? argv[1] : "data";
  std::ifstream input(dir + "/jog_input.txt"), expected(dir + "/jog_expected.txt");
  Recorder rec;
  std::unique_ptr<WheelJog> jog;
  WheelJog::Selection sel = {};
  std::string line;

  while (std::getline(input, line)) {
    std::istringstream f(line);
    char kind;
    f >> kind;
    if (kind == 'S') {
      static const float steps[] = { 0.001f, 0.01f, 0.1f, 1.0f };
      std::string name, mode;
      int scale, counts_per_click;
      f >> name >> mode >> scale >> counts_per_click;
      sel.mode = WheelJog::STEP;
      sel.axis = 'X';
      sel.step = steps[scale];
      sel.max_feed = 1000;  // the Modulus default
      jog.reset(new WheelJog(rec, counts_per_click));
      rec.lines.push_back("S " + name);
    } else {
      int counts;
      char state;
      f >> rec.now >> counts >> state;
      jog->poll(rec.now, counts, sel, state == 'I');
    }
  }

  size_t n = 0;
  std::string scenario;
  while (std::getline(expected, line)) {
    if (line[0] == 'S')
      scenario = line.substr(2);
    if (n >= rec.lines.size() || rec.lines[n] != line) {
      std::cout << "FAILED " << scenario << " message " << n << "\n  Modulus: " << line << "\n  Jog3K:   "
                << (n < rec.lines.size() ? rec.lines[n] : "(none)") << "\n";
      return 1;
    }
    n++;
  }
  if (n == 0 || n != rec.lines.size()) {
    std::cout << "FAILED, " << n << " messages expected, got " << rec.lines.size() << "\n";
    return 1;
  }
  std::cout << "wheel steps match Modulus, " << n << " messages\n";
  return testVelocity() ? 0 : 1;
}
