// Example native test: the real SkysightAsyncRequest against a fake server.
// build_native.sh LABEL native_skysight_request.cpp src/Weather/Skysight/Request.cpp
// Usage on the device: LABEL https://127.0.0.1:8443/status/ DIR
#include "Weather/Skysight/SkysightAPI.hpp"
#include "Weather/Skysight/Request.hpp"
#include "io/async/AsioThread.hpp"
#include "net/http/Init.hpp"

#include <atomic>
#include <string>
#include <thread>

#include <stdio.h>
#include <unistd.h>

using Status = SkysightRequest::Status;

// Replaces the only SkysightAPI function Request.cpp needs, which keeps the
// rest of the app out of the test.
void
SkysightAPI::ParseResponse(const tstring &&, const bool,
                           const SkysightRequestArgs)
{
}

static std::string
Slurp(const std::string &path)
{
  FILE *file = fopen(path.c_str(), "r");
  if (file == nullptr)
    return "<none>";
  char buffer[64];
  const size_t n = fread(buffer, 1, sizeof(buffer), file);
  fclose(file);
  return {buffer, n};
}

static Status
Get(const std::string &url, const std::string &path)
{
  SkysightAsyncRequest request(SkysightRequestArgs(url, path, true,
                                                   SkysightCallType::Data,
                                                   "EUROPE", "layer"));
  request.SetCredentials("dummy");
  request.Process();
  Status status;
  while ((status = request.GetStatus()) == Status::Idle ||
         status == Status::Busy)
    usleep(500);
  request.Done();
  return status;
}

int
main(int argc, char **argv)
{
  if (argc != 3)
    return 2;

  setvbuf(stdout, nullptr, _IONBF, 0);
  const std::string base = argv[1], dir = argv[2];

  AsioThread asio;
  asio.Start();
  Net::Initialise(asio.GetEventLoop());

  // The control: if a plain download fails, the setup is broken and no
  // other result of this run means anything.
  if (Get(base + "200", dir + "/x") != Status::Complete) {
    printf("INVALID RUN: the control download failed\n");
    _exit(3);
  }

  static constexpr struct {
    const char *name;
    Status status;
    const char *fresh, *cached;
  } cases[] = {
    {"200", Status::Complete, "BODY200", "BODY200"},
    {"302", Status::Error, "<none>", "OLD"},
    {"403", Status::Error, "<none>", "OLD"},
    {"404", Status::Error, "<none>", "OLD"},
    {"500", Status::Error, "<none>", "OLD"},
    {"429", Status::EmergencyStop, "<none>", "OLD"},
    {"truncated", Status::Error, "<none>", "OLD"},
  };

  int wrong = 0, total = 0;
  for (const auto &c : cases) {
    for (const bool cached : {false, true}) {
      const std::string path = dir + "/x";
      unlink(path.c_str());
      if (cached) {
        FILE *file = fopen(path.c_str(), "w");
        fputs("OLD", file);
        fclose(file);
      }

      const auto status = Get(base + c.name, path);
      const auto body = Slurp(path);
      ++total;
      if (status != c.status || body != (cached ? c.cached : c.fresh)) {
        ++wrong;
        printf("  wrong: %s cached=%d status=%d file='%s'\n",
               c.name, cached, (int)status, body.c_str());
      }
    }
  }
  printf("HTTP status cases: %d of %d wrong\n", wrong, total);

  // Memory and descriptor bugs that abort on Linux can be silent on Android,
  // so look for their side effects: does another thread's file survive?
  std::atomic<bool> stop{false};
  int files = 0, broken = 0;
  std::thread other([&]{
    const std::string path = dir + "/other";
    while (!stop) {
      FILE *file = fopen(path.c_str(), "w");
      bool ok = file != nullptr && fputs("a", file) >= 0 && fflush(file) == 0;
      usleep(300);
      ok = ok && fputs("b", file) >= 0 && fflush(file) == 0 &&
        fclose(file) == 0;
      ++files;
      broken += !ok;
    }
  });

  int complete = 0;
  constexpr int downloads = 60;
  for (int i = 0; i < downloads; ++i)
    complete += Get(base + "200", dir + "/y") == Status::Complete;
  stop = true;
  other.join();
  printf("downloads: %d of %d ok; other thread's files broken: %d of %d\n",
         complete, downloads, broken, files);

  _exit(wrong > 0 || broken > 0 || complete != downloads);
}
