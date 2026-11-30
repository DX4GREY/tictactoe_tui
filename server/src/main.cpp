// main.cpp — TicTacToe server entry point.
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "crypto.h"
#include "server.h"

namespace {
void onInt(int) {
  std::printf("\n[srv] stopped.\n");
  std::fflush(stdout);
  std::exit(0);
}
}  // namespace

int main(int argc, char** argv) {
  int port = 7070;
  std::string bindAddr = "0.0.0.0";
  bool verbose = true;

  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    auto next = [&](const char* def) -> std::string {
      if (i + 1 < argc) return argv[++i];
      return def;
    };
    if (a == "-p" || a == "--port") {
      port = std::atoi(next("7070").c_str());
    } else if (a == "-b" || a == "--bind") {
      bindAddr = next("0.0.0.0");
    } else if (a == "-v" || a == "--verbose") {
      verbose = true;
    } else if (a == "-q" || a == "--quiet") {
      verbose = false;
    } else if (a == "-h" || a == "--help") {
      std::printf(
          "Usage: tictactoe-server [options]\n"
          "  -p, --port N     TCP port (default 7070)\n"
          "  -b, --bind ADDR  bind address (default 0.0.0.0)\n"
          "  -q, --quiet      disable verbose logging\n"
          "  -h, --help       show this help\n");
      return 0;
    } else {
      std::fprintf(stderr, "Unknown option: %s (use --help)\n", a.c_str());
      return 1;
    }
  }
  if (port < 1 || port > 65535) {
    std::fprintf(stderr, "Invalid port: %d\n", port);
    return 1;
  }

  std::signal(SIGINT, onInt);
  std::signal(SIGTERM, onInt);
  std::signal(SIGPIPE, SIG_IGN);

  if (!sec::init()) {
    std::fprintf(stderr, "Failed to initialize ViChaos crypto.\n");
    return 1;
  }

  Server server(port, bindAddr, verbose);
  const int rc = server.run();
  sec::cleanup();
  return rc;
}
