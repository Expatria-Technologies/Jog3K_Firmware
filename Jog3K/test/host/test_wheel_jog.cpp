// Replays wheel input through WheelJog and compares every message, with its time, to the output
// recorded from the Modulus code. See data/README.md for how the recording was made.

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
      sel.mode = mode == "step" ? WheelJog::STEP : mode == "cont" ? WheelJog::CONT : WheelJog::VELO;
      sel.axis = 'X';
      sel.scale = scale;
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
  std::cout << "wheel jog matches Modulus, " << n << " messages\n";
  return 0;
}
