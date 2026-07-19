#include <ocell/sync/sync.hpp>

#include <cstdio>
#include <string>
#include <thread>

int main() {
  ocell::sync::bounded_queue<std::string> q{8};

  std::thread consumer{[&] {
    for (;;) {
      auto msg = q.pop();
      if (!msg) {
        break;
      }
      std::printf("got: %s\n", msg->c_str());
    }
  }};

  (void)q.push("hello");
  (void)q.push("ocell sync");
  q.close();
  consumer.join();
  return 0;
}
