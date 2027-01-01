// Replays wheel input in step mode through WheelJog and compares the distance moved up to each cancel, and the time
// of the cancel, to the output recorded from the Modulus code. The number of lines differs, as Modulus does not merge. See data/README.md for how the recording was made.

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

// Modulus does not cancel in step mode when the wheel reverses, so these have no common result.
static bool reverses(const std::string &line) {
  return line.rfind("S reverse", 0) == 0 || line.rfind("S random", 0) == 0;
}

// Turns the jogs between two cancels into their total distance. Leaves out the scenarios with reversals.
static std::vector<std::string> summary(const std::vector<std::string> &lines) {
  std::vector<std::string> result;
  float distance = 0;
  bool skip = false;
  const auto flush = [&]() {
    char text[32];
    snprintf(text, sizeof(text), "moved %.3f", std::fabs(distance) < 0.0005f ? 0.0f : distance);
    result.push_back(text);
    distance = 0;
  };
  for (const std::string &line : lines) {
    const size_t x = line.find(" X");
    if (line[0] == 'S') {
      if (!skip)
        flush();
      skip = reverses(line);
      if (!skip)
        result.push_back(line);
      continue;
    }
    if (skip)
      continue;
    if (line[0] != 'S' && x != std::string::npos)
      distance += std::stof(line.substr(x + 2));
    else {
      flush();
      result.push_back(line);
    }
  }
  if (!skip)
    flush();
  return result;
}

// Step mode sends the first click at once, then at most a line every 20 ms however fast the wheel turns.
static bool testStepTraffic() {
  bool ok = true;
  for (int clicks_per_s : { 20, 50, 100, 500 }) {
    Recorder rec;
    WheelJog wheel(rec, 4);
    const WheelJog::Selection sel = { WheelJog::STEP, 'X', 0.1f, 1000 };
    int counts = 0;
    for (uint32_t t = 0; t < 1000; t += 10) {
      const int total = 4 + t * clicks_per_s * 4 / 1000;
      rec.now = 5000 + t;
      wheel.poll(rec.now, total - counts, sel, true);
      counts = total;
    }
    const size_t most = clicks_per_s < 50 ? clicks_per_s : 50;
    uint32_t last = 0;
    bool spaced = true;
    for (const std::string &line : rec.lines) {
      const uint32_t ms = std::stoul(line);
      spaced = spaced && ms - last >= 20;
      last = ms;
    }
    if (rec.lines.empty() || rec.lines[0] != "5000 $J=G91 G21 X0.1000 F1000.0" || rec.lines.size() > most || !spaced) {
      std::cout << "FAILED step mode, " << clicks_per_s << " clicks/s: " << rec.lines.size() << " lines\n";
      ok = false;
    }
  }
  if (ok)
    std::cout << "wheel steps are merged\n";
  return ok;
}

// When jogging gets blocked, the last click may or may not have been sent, as the lines go out at other times.
static bool sameResult(const std::string &scenario, const std::string &a, const std::string &b) {
  if (a == b)
    return true;
  // 1200 clicks/s: Modulus can only send 8 clicks per poll and loses the rest, merged clicks all fit
  if (scenario.rfind("spin_step", 0) == 0)
    return a == "moved 360.000";
  if (scenario.rfind("blocked", 0) != 0 || a.rfind("moved ", 0) != 0 || b.rfind("moved ", 0) != 0)
    return false;
  const float step = 0.001f * std::pow(10.0f, scenario.back() - '0');
  return std::fabs(std::stof(a.substr(6)) - std::stof(b.substr(6))) < 1.01f * step;
}

// A change of direction cancels at once: the moves queued in the old direction can take many seconds.
static bool testStepReversal() {
  Recorder rec;
  WheelJog wheel(rec, 4);
  const WheelJog::Selection sel = { WheelJog::STEP, 'X', 1, 1000 };
  const int counts[] = { 4, 0, 4, 4, -2, 2, -2, -2, -4, 0 };
  for (int c : counts) {
    rec.now += 10;
    wheel.poll(rec.now, c, sel, true);
  }
  // Less than a click backwards is not a change of direction. The click waiting at 40 ms had not been sent yet.
  const std::vector<std::string> expected = {
    "10 $J=G91 G21 X1.0000 F1000.0", "30 $J=G91 G21 X1.0000 F1000.0", "50 $J=G91 G21 X1.0000 F1000.0",
    "80 0x85", "80 $J=G91 G21 X-1.0000 F1000.0", "100 $J=G91 G21 X-1.0000 F1000.0" };
  if (rec.lines == expected) {
    std::cout << "a change of direction cancels\n";
    return true;
  }
  std::cout << "FAILED change of direction:\n";
  for (const std::string &line : rec.lines)
    std::cout << "  " << line << "\n";
  return false;
}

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

  std::vector<std::string> modulus;
  while (std::getline(expected, line))
    modulus.push_back(line);
  modulus = summary(modulus);
  rec.lines = summary(rec.lines);

  size_t n = 0;
  std::string scenario;
  for (const std::string &line : modulus) {
    if (line[0] == 'S')
      scenario = line.substr(2);
    if (n >= rec.lines.size() || !sameResult(scenario, rec.lines[n], line)) {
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
  std::cout << "wheel steps match Modulus, " << n << " results\n";
  const bool traffic = testStepTraffic(), reversal = testStepReversal(), velocity = testVelocity();
  return traffic && reversal && velocity ? 0 : 1;
}
